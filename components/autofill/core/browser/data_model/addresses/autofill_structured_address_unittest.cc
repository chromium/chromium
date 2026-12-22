// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address.h"

#include <stddef.h>

#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_i18n_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component_test_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_test_util.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/geo/alternative_state_name_map.h"
#include "components/autofill/core/browser/geo/alternative_state_name_map_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::ASCIIToUTF16;

namespace autofill {

using AddressComponentTestValues = std::vector<AddressComponentTestValue>;

struct AddressLineParsingTestCase {
  std::string country_code;
  std::string street_address;
  std::string street_location;
  std::string street_name;
  std::string building_and_unit;
  std::string house_number;
  std::string subpremise;
  std::string overflow_and_landmark;
  std::string floor;
  std::string apartment;
  std::string apartment_type;
  std::string apartment_num;
  std::string overflow;
  std::string landmark;
  std::string between_streets;
  std::string admin_level_2;
  std::string cross_streets;
  std::string cross_streets_1;
  std::string cross_streets_2;
  std::string zip;
  std::string zip_prefix;
  std::string zip_suffix;
};

std::ostream& operator<<(std::ostream& out,
                         const AddressLineParsingTestCase& test_case) {
  out << "Country: " << test_case.country_code << std::endl;
  out << "Street address: " << test_case.street_address << std::endl;
  out << "Street location: " << test_case.street_location << std::endl;
  out << "Street name: " << test_case.street_name << std::endl;
  out << "House number: " << test_case.house_number << std::endl;
  out << "Floor: " << test_case.floor << std::endl;
  out << "Apartment: " << test_case.apartment << std::endl;
  out << "Overflow: " << test_case.overflow << std::endl;
  out << "Landmark: " << test_case.landmark << std::endl;
  out << "Between streets: " << test_case.between_streets << std::endl;
  out << "Admin level 2: " << test_case.admin_level_2 << std::endl;
  out << "Subpremise: " << test_case.subpremise << std::endl;
  out << "Cross streets: " << test_case.cross_streets << std::endl;
  out << "Cross streets 1: " << test_case.cross_streets_1 << std::endl;
  out << "Cross streets 2: " << test_case.cross_streets_2 << std::endl;
  out << "House number and apartment number: " << test_case.building_and_unit
      << std::endl;
  out << "Zip: " << test_case.zip << std::endl;
  out << "Zip prefix: " << test_case.zip_prefix << std::endl;
  out << "Zip suffix: " << test_case.zip_suffix << std::endl;
  return out;
}

class AutofillStructuredAddress : public testing::Test {
 private:
  base::test::ScopedFeatureList features_{
      {features::kAutofillUseCOAddressModel,
       features::kAutofillUseINAddressModel}};
};

void TestAddressLineParsing(const AddressLineParsingTestCase& test_case) {
  AddressComponentsStore address =
      i18n_model_definition::CreateAddressComponentModel(
          AddressCountryCode(test_case.country_code));
  const AddressComponentTestValues test_value = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = test_case.street_address,
       .status = VerificationStatus::kObserved}};

  SetTestValues(address.Root(), test_value);

  SCOPED_TRACE(test_case);

  const AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_COUNTRY,
       .value = test_case.country_code,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = test_case.street_address,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_LOCATION,
       .value = test_case.street_location,
       .status = VerificationStatus::kFormatted},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = test_case.street_name,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = test_case.house_number,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT,
       .value = test_case.apartment,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT_NUM,
       .value = test_case.apartment_num,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT_TYPE,
       .value = test_case.apartment_type,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_FLOOR,
       .value = test_case.floor,
       .status = VerificationStatus::kParsed}};
  VerifyTestValues(address.Root(), expectation);
}

void TestAddressLineFormatting(const AddressLineParsingTestCase& test_case) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel(
          AddressCountryCode(test_case.country_code));
  AddressComponent* root = store.Root();

  const AddressComponentTestValues test_value = {
      {.type = ADDRESS_HOME_COUNTRY,
       .value = test_case.country_code,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = test_case.street_name,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = test_case.house_number,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_FLOOR,
       .value = test_case.floor,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_APT_NUM,
       .value = test_case.apartment_num,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_APT_TYPE,
       .value = test_case.apartment_type,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LANDMARK,
       .value = test_case.landmark,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_BETWEEN_STREETS,
       .value = test_case.between_streets,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_ADMIN_LEVEL2,
       .value = test_case.admin_level_2,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_OVERFLOW,
       .value = test_case.overflow,
       .status = VerificationStatus::kObserved}};

  SetTestValues(root, test_value);

  SCOPED_TRACE(test_case);

  const AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_COUNTRY,
       .value = test_case.country_code,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = test_case.street_address,
       .status = VerificationStatus::kFormatted},
      {.type = ADDRESS_HOME_STREET_LOCATION,
       .value = test_case.street_location,
       .status = VerificationStatus::kFormatted},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = test_case.street_name,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = test_case.house_number,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_APT_NUM,
       .value = test_case.apartment_num,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_APT_TYPE,
       .value = test_case.apartment_type,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_FLOOR,
       .value = test_case.floor,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LANDMARK,
       .value = test_case.landmark,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_BETWEEN_STREETS,
       .value = test_case.between_streets,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_ADMIN_LEVEL2,
       .value = test_case.admin_level_2,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_OVERFLOW,
       .value = test_case.overflow,
       .status = VerificationStatus::kObserved}};
  VerifyTestValues(root, expectation);
}

using AddressComponentTestValues = std::vector<AddressComponentTestValue>;

namespace {

TEST_F(AutofillStructuredAddress, ParseStreetAddress) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.street_address = "Erika-Mann-Str. 33",
       .street_location = "Erika-Mann-Str. 33",
       .street_name = "Erika-Mann-Str.",
       .house_number = "33"},
      {.street_address = "Implerstr. 73a",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.street_address = "Implerstr. 73a Obergeschoss 2 Wohnung 3",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .floor = "2",
       .apartment_num = "3"},
      {.street_address = "Implerstr. 73a OG 2",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .floor = "2"},
      {.street_address = "Implerstr. 73a 2. OG",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .floor = "2"},
      {.street_address = "Implerstr. no 73a",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.street_address = "Implerstr. °73a",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.street_address = "Implerstr. number 73a",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "GB",
       .street_address = "1600 Amphitheatre Parkway",
       .street_location = "1600 Amphitheatre Parkway",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600"},
      {.country_code = "GB",
       .street_address = "1600 Amphitheatre Parkway, Floor 6 Apt 12",
       .street_location = "1600 Amphitheatre Parkway",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600",
       .floor = "6",
       .apartment_num = "12"},
      {.country_code = "ES",
       .street_address = "Av. Paulista 1098, 1º andar, apto. 101",
       .street_location = "Av. Paulista 1098",
       .street_name = "Av. Paulista",
       .house_number = "1098",
       .floor = "1",
       .apartment_num = "101"},
      // Examples for Mexico.
      {.street_address = "Street Name 12 - Piso 13 - 14",
       .street_location = "Street Name 12",
       .street_name = "Street Name",
       .house_number = "12",
       .floor = "13",
       .apartment_num = "14"},
      {.street_address = "Street Name 12 - 14",
       .street_location = "Street Name 12",
       .street_name = "Street Name",
       .house_number = "12",
       .floor = "",
       .apartment_num = "14"},
      {.street_address = "Street Name 12 - Piso 13",
       .street_location = "Street Name 12",
       .street_name = "Street Name",
       .house_number = "12",
       .floor = "13",
       .apartment_num = ""},
      // Examples for Spain.
      {.street_address = "Street Name 1, 2º, 3ª",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .floor = "2",
       .apartment_num = "3"},
      {.street_address = "Street Name 1, 2º",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .floor = "2",
       .apartment_num = ""},
      {.street_address = "Street Name 1, 3ª",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .floor = "",
       .apartment_num = "3"},
      // Regression test for crbug.com/365252089 (the trailing \n is important
      // because it means that the AddressLinesDecomposition part of the
      // street-address-alternative-1 cascade failed and the legacy fallback
      // regular expressions tried to bind an apartment number which is not part
      // of the DE custom hierarchy).
      {.country_code = "DE", .street_address = "2 Foo, Apt 2\n"},
  };

  for (const auto& test_case : test_cases) {
    TestAddressLineParsing(test_case);
  }
}

TEST_F(AutofillStructuredAddress, ParseMultiLineStreetAddress) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.street_address = "Implerstr. 73a\nObergeschoss 2 Wohnung 3",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .floor = "2",
       .apartment_num = "3"},
      {.street_address = "Implerstr. 73a\nSome Unparsable Text",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "ZA",
       .street_address = "1600 Amphitheatre Parkway\nFloor 6 Apt 12",
       .street_location = "1600 Amphitheatre Parkway",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600",
       .floor = "6",
       .apartment_num = "12"},
      {.country_code = "ZA",
       .street_address = "1600 Amphitheatre Parkway\nSome UnparsableText",
       .street_location = "1600 Amphitheatre Parkway",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600"},
      {.country_code = "ES",
       .street_address = "Av. Paulista 1098\n1º andar, apto. 101",
       .street_location = "Av. Paulista 1098",
       .street_name = "Av. Paulista",
       .house_number = "1098",
       .floor = "1",
       .apartment_num = "101"}};

  for (const auto& test_case : test_cases) {
    TestAddressLineParsing(test_case);
  }
}

TEST_F(AutofillStructuredAddress, TestStreetAddressFormatting) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "BR",
       .street_address = "Av. Brigadeiro Faria Lima, 3477\nAndar 1, Apto 2",
       .street_location = "Av. Brigadeiro Faria Lima, 3477",
       .street_name = "Av. Brigadeiro Faria Lima",
       .house_number = "3477",
       .floor = "1",
       .apartment_type = "Apto",
       .apartment_num = "2",
       .overflow = "Andar 1, Apto 2"},
      // TODO(crbug.com/40275657): Build conditional address formatting to
      // support cases where the apt_type is not present.
      {.country_code = "BR",
       .street_address = "Av. Brigadeiro Faria Lima, 3477\nAndar 1, 2",
       .street_location = "Av. Brigadeiro Faria Lima, 3477",
       .street_name = "Av. Brigadeiro Faria Lima",
       .house_number = "3477",
       .floor = "1",
       .apartment_num = "2",
       .overflow = "Andar 1, 2"},
      {.country_code = "DE",
       .street_address = "Erika-Mann-Str. 33",
       .street_location = "Erika-Mann-Str. 33",
       .street_name = "Erika-Mann-Str.",
       .house_number = "33"},
      {.country_code = "DE",
       .street_address = "Erika-Mann-Str. 33\n2. Stock, 12. Wohnung",
       .street_location = "Erika-Mann-Str. 33",
       .street_name = "Erika-Mann-Str.",
       .house_number = "33",
       .overflow = "2. Stock, 12. Wohnung"},
      {.country_code = "XX",
       .street_address = "Amphitheatre Parkway 1600\nApt. 12, Floor 6",
       .street_location = "Amphitheatre Parkway 1600",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600",
       .floor = "6",
       .apartment_num = "12"},
      // Examples for Mexico.
      {.country_code = "MX",
       .street_address = "StreetName 12, Piso 13, Apto 14",
       .street_location = "StreetName 12",
       .street_name = "StreetName",
       .house_number = "12",
       .floor = "13",
       .apartment_type = "Apto",
       .apartment_num = "14",
       .admin_level_2 = "Guanajuato"},
      {.country_code = "MX",
       .street_address = "StreetName 12, 14",
       .street_location = "StreetName 12",
       .street_name = "StreetName",
       .house_number = "12",
       .floor = "",
       .apartment_num = "14",
       .admin_level_2 = "Oaxaca"},
      {.country_code = "MX",
       .street_address = "StreetName 12, Piso 13",
       .street_location = "StreetName 12",
       .street_name = "StreetName",
       .house_number = "12",
       .floor = "13",
       .apartment_num = "",
       .admin_level_2 = "Puebla"},
      // Examples for Spain.
      {.country_code = "ES",
       .street_address = "Street Name 1, 3ª",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .floor = "",
       .apartment_num = "3"},
      {.country_code = "ES",
       .street_address = "Street Name 1, 2º",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .floor = "2",
       .apartment_num = ""},
      {.country_code = "ES",
       .street_address = "Street Name 1, 2º, 3ª",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .floor = "2",
       .apartment_num = "3"},
  };

  for (const auto& test_case : test_cases) {
    TestAddressLineFormatting(test_case);
  }
}

// Test setting the first address line.
TEST_F(AutofillStructuredAddress, TestSettingsAddressLine1) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();

  AddressComponentTestValues test_values = {
      {.type = ADDRESS_HOME_LINE1,
       .value = "line1",
       .status = VerificationStatus::kObserved}};

  SetTestValues(store.Root(), test_values);

  AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_LINE1,
       .value = "line1",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "line1",
       .status = VerificationStatus::kObserved}};

  VerifyTestValues(store.Root(), expectation);
}

// Test settings all three address lines.
TEST_F(AutofillStructuredAddress, TestSettingsAddressLines) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();

  AddressComponentTestValues test_values = {
      {.type = ADDRESS_HOME_LINE1,
       .value = "line1",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE2,
       .value = "line2",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE3,
       .value = "line3",
       .status = VerificationStatus::kObserved}};

  SetTestValues(store.Root(), test_values);

  AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_LINE1,
       .value = "line1",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE2,
       .value = "line2",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE3,
       .value = "line3",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "line1\nline2\nline3",
       .status = VerificationStatus::kObserved}};

  VerifyTestValues(store.Root(), expectation);
}

// Test setting the home street address and retrieving the address lines.
TEST_F(AutofillStructuredAddress, TestGettingAddressLines) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();

  AddressComponentTestValues test_values = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "line1\nline2\nline3",
       .status = VerificationStatus::kObserved}};

  SetTestValues(store.Root(), test_values);

  AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_LINE1,
       .value = "line1",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE2,
       .value = "line2",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE3,
       .value = "line3",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "line1\nline2\nline3",
       .status = VerificationStatus::kObserved}};

  VerifyTestValues(store.Root(), expectation);
}

// Test setting the home street address and retrieving the address lines.
TEST_F(AutofillStructuredAddress,
       TestGettingAddressLines_JoinedAdditionalLines) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();

  AddressComponentTestValues test_values = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "line1\nline2\nline3\nline4",
       .status = VerificationStatus::kObserved}};

  SetTestValues(store.Root(), test_values);

  AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_LINE1,
       .value = "line1",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE2,
       .value = "line2",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_LINE3,
       .value = "line3 line4",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "line1\nline2\nline3\nline4",
       .status = VerificationStatus::kObserved}};

  VerifyTestValues(store.Root(), expectation);
}

// Tests that a structured address gets successfully migrated and subsequently
// completed.
TEST_F(AutofillStructuredAddress, TestMigrationAndFinalization) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponent* root = store.Root();

  // The test uses Great Britain as its address model contains all the address
  // tokens described below.
  AddressComponentTestValues test_values = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "123 Street name",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "GB",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_STATE,
       .value = "CA",
       .status = VerificationStatus::kNoStatus}};

  SetTestValues(root, test_values, /*finalize=*/false);

  // Invoke the migration. This should only change the verification statuses of
  // the set values.
  root->MigrateLegacyStructure();

  AddressComponentTestValues expectation_after_migration = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "123 Street name",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "GB",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STATE,
       .value = "CA",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_ADDRESS,
       .value = "",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_CITY,
       .value = "",
       .status = VerificationStatus::kNoStatus},
  };

  VerifyTestValues(root, expectation_after_migration);

  // Complete the address tree and check the expectations.
  root->CompleteFullTree();

  AddressComponentTestValues expectation_after_completion = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "123 Street name",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "GB",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STATE,
       .value = "CA",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_ADDRESS,
       .value = "123 Street name\nCA",
       .status = VerificationStatus::kFormatted},
      {.type = ADDRESS_HOME_CITY,
       .value = "",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = "Street name",
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = "123",
       .status = VerificationStatus::kParsed},
  };

  VerifyTestValues(root, expectation_after_completion);
}

// Tests that the migration does not happen of the root node
// (ADDRESS_HOME_ADDRESS) already has a verification status.
TEST_F(AutofillStructuredAddress,
       TestMigrationAndFinalization_AlreadyMigrated) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponent* root = store.Root();

  AddressComponentTestValues test_values = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "123 Street name",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "US",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_STATE,
       .value = "CA",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_ADDRESS,
       .value = "the address",
       .status = VerificationStatus::kFormatted}};

  SetTestValues(root, test_values, /*finalize=*/false);

  // Invoke the migration. Since the ADDRESS_HOME_ADDRESS node already has a
  // verification status, the address is considered as already migrated.
  root->MigrateLegacyStructure();

  // Verify that the address was not changed by the migration.
  VerifyTestValues(root, test_values);
}

// Tests that a valid address structure is not wiped.
TEST_F(AutofillStructuredAddress,
       TestWipingAnInvalidSubstructure_ValidStructure) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponent* root = store.Root();
  AddressComponentTestValues address_with_valid_structure = {
      // This structure is valid because all structured components are contained
      // in the unstructured representation.
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "123 Street name",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = "Street name",
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = "123",
       .status = VerificationStatus::kParsed},
  };

  SetTestValues(root, address_with_valid_structure,
                /*finalize=*/false);

  EXPECT_FALSE(root->WipeInvalidStructure());
  VerifyTestValues(root, address_with_valid_structure);
}

// Tests that an invalid address structure is wiped.
TEST_F(AutofillStructuredAddress,
       TestWipingAnInvalidSubstructure_InValidStructure) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponent* root = store.Root();
  AddressComponentTestValues address_with_valid_structure = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "Some other name",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_LOCATION,
       .value = "Street name 123",
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = "Street name",
       .status = VerificationStatus::kParsed},
      // The structure is invalid, because the house number is not contained in
      // the unstructured street address.
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = "123",
       .status = VerificationStatus::kParsed},
  };

  SetTestValues(root, address_with_valid_structure,
                /*finalize=*/false);

  EXPECT_TRUE(root->WipeInvalidStructure());

  AddressComponentTestValues address_with_wiped_structure = {
      {.type = ADDRESS_HOME_STREET_ADDRESS,
       .value = "Some other name",
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_STREET_NAME,
       .value = "",
       .status = VerificationStatus::kNoStatus},
      {.type = ADDRESS_HOME_HOUSE_NUMBER,
       .value = "",
       .status = VerificationStatus::kNoStatus},
  };
  VerifyTestValues(root, address_with_wiped_structure);
}

// Test that the correct common country between structured addresses is
// computed.
TEST_F(AutofillStructuredAddress, TestGetCommonCountry) {
  AddressComponentsStore address1 =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponentsStore address2 =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponent* country1 =
      test_api(*address1.Root()).GetNodeForType(ADDRESS_HOME_COUNTRY);
  AddressComponent* country2 =
      test_api(*address2.Root()).GetNodeForType(ADDRESS_HOME_COUNTRY);

  // No countries set.
  EXPECT_EQ(AddressComponent::GetCommonCountry(country1->GetCountryCode(),
                                               country2->GetCountryCode()),
            AddressCountryCode(""));
  EXPECT_EQ(AddressComponent::GetCommonCountry(country2->GetCountryCode(),
                                               country1->GetCountryCode()),
            AddressCountryCode(""));

  // If exactly one country is set, use it as their common one.
  country1->SetValue(u"AT", VerificationStatus::kObserved);
  EXPECT_EQ(AddressComponent::GetCommonCountry(country1->GetCountryCode(),
                                               country2->GetCountryCode()),
            AddressCountryCode("AT"));
  EXPECT_EQ(AddressComponent::GetCommonCountry(country2->GetCountryCode(),
                                               country1->GetCountryCode()),
            AddressCountryCode("AT"));

  // If both are set to the same value, use it as their common one.
  country2->SetValue(u"AT", VerificationStatus::kObserved);
  EXPECT_EQ(AddressComponent::GetCommonCountry(country1->GetCountryCode(),
                                               country2->GetCountryCode()),
            AddressCountryCode("AT"));
  EXPECT_EQ(AddressComponent::GetCommonCountry(country2->GetCountryCode(),
                                               country1->GetCountryCode()),
            AddressCountryCode("AT"));

  // If both have a different value, there is no common one.
  country2->SetValue(u"DE", VerificationStatus::kObserved);
  EXPECT_EQ(AddressComponent::GetCommonCountry(country1->GetCountryCode(),
                                               country2->GetCountryCode()),
            AddressCountryCode(""));
  EXPECT_EQ(AddressComponent::GetCommonCountry(country2->GetCountryCode(),
                                               country1->GetCountryCode()),
            AddressCountryCode(""));
}

// Tests retrieving a value for comparison for a field type.
TEST_F(AutofillStructuredAddress, TestGetValueForComparisonForType) {
  AddressComponentsStore store =
      i18n_model_definition::CreateAddressComponentModel();

  AddressComponent* country_code =
      test_api(*store.Root()).GetNodeForType(ADDRESS_HOME_COUNTRY);
  country_code->SetValue(u"US", VerificationStatus::kObserved);

  AddressComponent* street_address =
      test_api(*store.Root()).GetNodeForType(ADDRESS_HOME_STREET_ADDRESS);
  EXPECT_TRUE(street_address->SetValueForType(ADDRESS_HOME_STREET_ADDRESS,
                                              u"Main Street\nOther Street",
                                              VerificationStatus::kObserved));
  EXPECT_EQ(street_address->GetValueForComparisonForType(
                ADDRESS_HOME_STREET_ADDRESS, street_address->GetCountryCode()),
            u"main st other st");
  EXPECT_EQ(street_address->GetValueForComparisonForType(
                ADDRESS_HOME_LINE1, street_address->GetCountryCode()),
            u"main st");
  EXPECT_EQ(street_address->GetValueForComparisonForType(
                ADDRESS_HOME_LINE2, street_address->GetCountryCode()),
            u"other st");
  EXPECT_TRUE(street_address
                  ->GetValueForComparisonForType(
                      ADDRESS_HOME_LINE3, street_address->GetCountryCode())
                  .empty());
}

// Tests that when merging two equivalent street addresses, the longer one is
// preferred in merging.
TEST_F(AutofillStructuredAddress,
       LongerEquivalentStreetAddressHasPrecedenceInMerging) {
  AddressComponentsStore old_address_1 =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponentsStore old_address_2 =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponentsStore new_longer_address =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponentsStore new_shorter_address =
      i18n_model_definition::CreateAddressComponentModel();
  auto* old_street_1 = test_api(*old_address_1.Root())
                           .GetNodeForType(ADDRESS_HOME_STREET_ADDRESS);
  auto* old_street_2 = test_api(*old_address_2.Root())
                           .GetNodeForType(ADDRESS_HOME_STREET_ADDRESS);
  auto* new_longer_street = test_api(*new_longer_address.Root())
                                .GetNodeForType(ADDRESS_HOME_STREET_ADDRESS);
  auto* new_shorter_street = test_api(*new_shorter_address.Root())
                                 .GetNodeForType(ADDRESS_HOME_STREET_ADDRESS);

  old_street_1->SetValue(u"123 Main Street Av", VerificationStatus::kParsed);
  old_street_2->SetValue(u"123 Main Street Av", VerificationStatus::kParsed);
  new_longer_street->SetValue(u"123 Main Street Avenue",
                              VerificationStatus::kParsed);
  new_shorter_street->SetValue(u"123 Main St Av", VerificationStatus::kParsed);

  old_street_1->MergeWithComponent(*new_longer_street,
                                   /*newer_was_more_recently_used=*/true);
  EXPECT_EQ(old_street_1->GetValue(), new_longer_street->GetValue());

  old_street_2->MergeWithComponent(*new_shorter_street,
                                   /*newer_was_more_recently_used=*/true);
  EXPECT_NE(old_street_2->GetValue(), new_shorter_street->GetValue());
}

struct MergeStatesWithCanonicalNamesTestCase {
  std::string older_state;
  VerificationStatus older_status;
  std::string newer_state;
  VerificationStatus newer_status;
  std::string expectation;
  bool is_mergeable;
};

class MergeStatesWithCanonicalNamesTest
    : public testing::Test,
      public testing::WithParamInterface<
          MergeStatesWithCanonicalNamesTestCase> {
 private:
  void SetUp() override {
    AlternativeStateNameMap::GetInstance()
        ->ClearAlternativeStateNameMapForTesting();

    test::PopulateAlternativeStateNameMapForTesting(
        "XX", "CS",
        {{.canonical_name = "CanonicalState",
          .abbreviations = {"AS"},
          .alternative_names = {"CoolState"}}});
    test::PopulateAlternativeStateNameMapForTesting(
        "XX", "OS",
        {{.canonical_name = "OtherState",
          .abbreviations = {"OS"},
          .alternative_names = {""}}});
  }
};

// Test that the correct country for merging structured addresses is computed.
TEST_P(MergeStatesWithCanonicalNamesTest, MergeTest) {
  MergeStatesWithCanonicalNamesTestCase test_case = GetParam();

  AddressComponentTestValues older_values = {
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "XX",
       .status = VerificationStatus::kUserVerified},
      {.type = ADDRESS_HOME_STATE,
       .value = test_case.older_state,
       .status = test_case.older_status},
  };

  AddressComponentTestValues newer_values = {
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "XX",
       .status = VerificationStatus::kUserVerified},
      {.type = ADDRESS_HOME_STATE,
       .value = test_case.newer_state,
       .status = test_case.newer_status},
  };

  // In the expectations it is already assumed that the higher
  // verification status should always win.
  AddressComponentTestValues expectation_values = {
      {.type = ADDRESS_HOME_COUNTRY,
       .value = "XX",
       .status = VerificationStatus::kUserVerified},
      {.type = ADDRESS_HOME_STATE,
       .value = test_case.expectation,
       .status = IsLessSignificantVerificationStatus(test_case.older_status,
                                                     test_case.newer_status)
                     ? test_case.newer_status
                     : test_case.older_status},
  };

  AddressComponentsStore older_address =
      i18n_model_definition::CreateAddressComponentModel();
  SetTestValues(older_address.Root(), older_values);

  AddressComponentsStore newer_address =
      i18n_model_definition::CreateAddressComponentModel();
  SetTestValues(newer_address.Root(), newer_values);

  EXPECT_EQ(
      older_address.Root()->IsMergeableWithComponent(*newer_address.Root()),
      test_case.is_mergeable);

  AddressComponentsStore expectation_address =
      i18n_model_definition::CreateAddressComponentModel();
  SetTestValues(expectation_address.Root(), expectation_values);

  older_address.Root()->MergeWithComponent(
      *newer_address.Root(), /*newer_was_more_recently_used=*/true);
  EXPECT_TRUE(older_address.Root()->SameAs(*expectation_address.Root()));
}

INSTANTIATE_TEST_SUITE_P(
    AutofillStructuredAddress,
    MergeStatesWithCanonicalNamesTest,
    ::testing::Values(

        // Both have the same canonical name but the older one has the better
        // status and should win in the merge.
        MergeStatesWithCanonicalNamesTestCase{
            "CanonicalState", VerificationStatus::kUserVerified, "CoolState",
            VerificationStatus::kParsed, "CanonicalState", true},

        // Both have the same canonical name but the newer one has the better
        // status and should win in the merge.
        MergeStatesWithCanonicalNamesTestCase{
            "CanonicalState", VerificationStatus::kObserved, "CoolState",
            VerificationStatus::kUserVerified, "CoolState", true},

        // The newer one has no canonical name but the value is a substring of
        // the older one. The older has a higher status and should win.
        MergeStatesWithCanonicalNamesTestCase{
            "CanonicalState", VerificationStatus::kUserVerified, "state",
            VerificationStatus::kParsed, "CanonicalState", true},

        // The other way round: Now the old one remains because it is a
        // substring and has the better status.
        MergeStatesWithCanonicalNamesTestCase{
            "state", VerificationStatus::kUserVerified, "CanonicalState",
            VerificationStatus::kParsed, "state", true},

        // Those two are not mergeable but both have a canonical name.
        MergeStatesWithCanonicalNamesTestCase{
            "CanonicalState", VerificationStatus::kUserVerified, "OtherState",
            VerificationStatus::kParsed, "CanonicalState", false},

        // Here the newer one does not have a canonical test.
        MergeStatesWithCanonicalNamesTestCase{
            "CanonicalState", VerificationStatus::kUserVerified, "Random",
            VerificationStatus::kParsed, "CanonicalState", false}));

TEST_F(AutofillStructuredAddress, ParseStreetAddressLegacy) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "",
       .street_address = "Erika-Mann-Str. 33",
       .street_location = "Erika-Mann-Str. 33",
       .street_name = "Erika-Mann-Str.",
       .house_number = "33"},
      {.country_code = "",
       .street_address = "Implerstr. 73a",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "",
       .street_address = "Implerstr. 73a Obergeschoss 2 Wohnung 3",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .subpremise = "Obergeschoss 2 Wohnung 3",
       .floor = "2",
       .apartment_num = "3"},
      {.country_code = "",
       .street_address = "Implerstr. 73a OG 2",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .subpremise = "OG 2",
       .floor = "2"},
      {.country_code = "",
       .street_address = "Implerstr. 73a 2. OG",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .subpremise = "2. OG",
       .floor = "2"},
      {.country_code = "",
       .street_address = "Implerstr. no 73a",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "",
       .street_address = "1600 Amphitheatre Parkway",
       .street_location = "Amphitheatre Parkway 1600",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600"},
      {.country_code = "",
       .street_address = "1600 Amphitheatre Parkway, Floor 6 Apt 12",
       .street_location = "Amphitheatre Parkway 1600",
       .street_name = "Amphitheatre Parkway",
       .house_number = "1600",
       .subpremise = "Floor 6 Apt 12",
       .floor = "6",
       .apartment_num = "12"},
      {.country_code = "",
       .street_address = "Av. Paulista, 1098, 1º andar, apto. 101",
       .street_location = "Av. Paulista 1098",
       .street_name = "Av. Paulista",
       .house_number = "1098",
       .subpremise = "1º andar, apto. 101",
       .floor = "1",
       .apartment_num = "101"},
      {.country_code = "",
       .street_address = "Street Name 12 - Piso 13 - 14",
       .street_location = "Street Name 12",
       .street_name = "Street Name",
       .house_number = "12",
       .subpremise = "- Piso 13 - 14",
       .floor = "13",
       .apartment_num = "14"},
      {.country_code = "",
       .street_address = "Street Name 12 - 14",
       .street_location = "Street Name 12",
       .street_name = "Street Name",
       .house_number = "12",
       .subpremise = "- 14",
       .apartment_num = "14"},
      {.country_code = "",
       .street_address = "Street Name 12 - Piso 13",
       .street_location = "Street Name 12",
       .street_name = "Street Name",
       .house_number = "12",
       .subpremise = "- Piso 13",
       .floor = "13"},
      {.country_code = "",
       .street_address = "Street Name 1, 2º, 3ª",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .subpremise = "2º, 3ª",
       .floor = "2",
       .apartment_num = "3"},
      {.country_code = "",
       .street_address = "Street Name 1, 2º",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .subpremise = "2º",
       .floor = "2"},
      {.country_code = "",
       .street_address = "Street Name 1, 3ª",
       .street_location = "Street Name 1",
       .street_name = "Street Name",
       .house_number = "1",
       .subpremise = "3ª",
       .apartment_num = "3"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed}};
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressMX) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples for Mexico.
      {.country_code = "MX",
       // Street and house number, default case: separated by space
       .street_address = "Avenida Álvaro Obregón 1234",
       .street_location = "Avenida Álvaro Obregón 1234",
       .street_name = "Avenida Álvaro Obregón",
       .house_number = "1234"},
      {.country_code = "MX",
       // Street and house number, separated with #
       .street_address = "Avenida Álvaro Obregón #1234",
       .street_location = "Avenida Álvaro Obregón #1234",
       .street_name = "Avenida Álvaro Obregón",
       .house_number = "1234"},
      {.country_code = "MX",
       // Street and house number, separated with No.
       .street_address = "Avenida Álvaro Obregón No. 1234",
       .street_location = "Avenida Álvaro Obregón No. 1234",
       .street_name = "Avenida Álvaro Obregón",
       .house_number = "1234"},
      {.country_code = "MX",
       // Street and house number, with KM position
       .street_address = "Avenida Álvaro Obregón KM 1234",
       .street_location = "Avenida Álvaro Obregón KM 1234",
       .street_name = "Avenida Álvaro Obregón",
       .house_number = "KM 1234"},
      {.country_code = "MX",
       // Street and house number, without a number
       .street_address = "Avenida Álvaro Obregón S/N",
       .street_location = "Avenida Álvaro Obregón S/N",
       .street_name = "Avenida Álvaro Obregón",
       .house_number = "S/N"},
      {.country_code = "MX",
       .street_address = "Avenida Álvaro Obregón 1234, Piso 10, Apartamento 5A "
                         "Entre Calles Tonalá y Monterrey",
       .street_location = "Avenida Álvaro Obregón 1234",
       .street_name = "Avenida Álvaro Obregón",
       .house_number = "1234",
       .subpremise = "Piso 10, Apartamento 5A",
       .floor = "10",
       .apartment = "Apartamento 5A",
       .apartment_type = "Apartamento",
       .apartment_num = "5A",
       .overflow = "Entre Calles Tonalá y Monterrey",
       .cross_streets = "Tonalá y Monterrey",
       .cross_streets_1 = "Tonalá",
       .cross_streets_2 = "Monterrey"},
      {.country_code = "MX",
       .street_address = "Avenida Paseo de la Reforma 505 piso 2, interior 201"
                         ", entre Río Sena y Río Neva",
       .street_location = "Avenida Paseo de la Reforma 505",
       .street_name = "Avenida Paseo de la Reforma",
       .house_number = "505",
       .subpremise = "Piso 2, interior 201",
       .floor = "2",
       .apartment = "interior 201",
       .apartment_type = "interior",
       .apartment_num = "201",
       .overflow = "Entre Calles Río Sena y Río Neva",
       .cross_streets = "Río Sena y Río Neva",
       .cross_streets_1 = "Río Sena",
       .cross_streets_2 = "Río Neva"},
      {.country_code = "MX",
       .street_address = "Calle 60 Norte, número 262, departamento 3, cerca "
                         "del Rio Bravo, planta baja, entre 35 y 37",
       .street_location = "Calle 60 Norte, número 262",
       .street_name = "Calle 60 Norte",
       .house_number = "262",
       .subpremise = "departamento 3",
       .apartment = "departamento 3",
       .apartment_type = "departamento",
       .apartment_num = "3",
       .overflow = "Entre Calles 35 y 37 Rio Bravo",
       .landmark = " Rio Bravo",
       .cross_streets = "35 y 37",
       .cross_streets_1 = "35",
       .cross_streets_2 = "37"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_APT,
         .value = test_case.apartment,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_BETWEEN_STREETS,
         .value = test_case.cross_streets,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_1,
         .value = test_case.cross_streets_1,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_2,
         .value = test_case.cross_streets_2,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_LANDMARK,
         .value = test_case.landmark,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseSubpremiseMX) {
  AddressComponentsStore address =
      i18n_model_definition::CreateAddressComponentModel(
          AddressCountryCode("MX"));

  AddressLineParsingTestCase test_case = {.subpremise = "apto 12, piso 1",
                                          .floor = "1",
                                          .apartment = "apto 12",
                                          .apartment_type = "apto",
                                          .apartment_num = "12"};

  const AddressComponentTestValues test_value = {
      {.type = ADDRESS_HOME_SUBPREMISE,
       .value = test_case.subpremise,
       .status = VerificationStatus::kObserved}};

  SetTestValues(address.Root(), test_value);

  const AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_SUBPREMISE,
       .value = test_case.subpremise,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_APT,
       .value = test_case.apartment,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT_TYPE,
       .value = test_case.apartment_type,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT_NUM,
       .value = test_case.apartment_num,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_FLOOR,
       .value = test_case.floor,
       .status = VerificationStatus::kParsed}};
  VerifyTestValues(address.Root(), expectation);
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressBR) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples for Brasil.
      {.country_code = "BR",
       // Street and house number, default case: separated by comma.
       .street_address = "Avenida Mem de Sá, 1234",
       .street_location = "Avenida Mem de Sá, 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "1234"},
      {.country_code = "BR",
       // Street and house number, default case: separated by -.
       .street_address = "Avenida Mem de Sá - 1234",
       .street_location = "Avenida Mem de Sá - 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "1234"},
      {.country_code = "BR",
       // Street and house number, default case: separated by comma with nº
       // prefix.
       .street_address = "Avenida Mem de Sá, nº 1234",
       .street_location = "Avenida Mem de Sá, nº 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "1234"},
      {.country_code = "BR",
       // Street and house number, default case: separated by comma with KM
       // position.
       .street_address = "Avenida Mem de Sá, KM 1234",
       .street_location = "Avenida Mem de Sá, KM 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "KM 1234"},
      {.country_code = "BR",
       // A full street address.
       .street_address =
           "Avenida Mem de Sá, 1234 apto 12, andar 1\n referência: "
           "foo\n something else",
       .street_location = "Avenida Mem de Sá, 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "1234",
       .subpremise = "Andar 1, apto 12",
       .overflow_and_landmark = "Andar 1, apto 12\nPonto de referência: foo",
       .floor = "1",
       .apartment = "apto 12",
       .apartment_type = "apto",
       .apartment_num = "12",
       .overflow = "Andar 1, apto 12",
       .landmark = "foo"},
      {.country_code = "BR",
       // A full street address, v2 (floor in separate row).
       .street_address =
           "Avenida Mem de Sá, 1234\n apto 12\n andar 1\n referência: "
           "foo\n something else",
       .street_location = "Avenida Mem de Sá, 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "1234",
       .subpremise = "Andar 1, apto 12",
       .overflow_and_landmark = "Andar 1, apto 12\nPonto de referência: foo",
       .floor = "1",
       .apartment = "apto 12",
       .apartment_type = "apto",
       .apartment_num = "12",
       .overflow = "Andar 1, apto 12",
       .landmark = "foo"},
      {.country_code = "BR",
       // A full street address, v3 (in-building-loation in line 1).
       .street_address = "Avenida Mem de Sá, 1234, andar 1, apto "
                         "12\nreferência: foo\nsomething else",
       .street_location = "Avenida Mem de Sá, 1234",
       .street_name = "Avenida Mem de Sá",
       .house_number = "1234",
       .subpremise = "Andar 1, apto 12",
       .overflow_and_landmark = "Andar 1, apto 12\nPonto de referência: foo",
       .floor = "1",
       .apartment = "apto 12",
       .apartment_type = "apto",
       .apartment_num = "12",
       .overflow = "Andar 1, apto 12",
       .landmark = "foo"},
      {.country_code = "BR",
       // A full street address, v4 (don't discover a street-location from line
       // 2).
       .street_address = "Something else\nAvenida Mem de Sá, 1234, andar 1, "
                         "apto 12\nreferência: foo\nsomething else",
       .subpremise = "Andar 1, apto 12",
       .overflow_and_landmark = "Andar 1, apto 12\nPonto de referência: foo",
       .floor = "1",
       .apartment = "apto 12",
       .apartment_type = "apto",
       .apartment_num = "12",
       .overflow = "Andar 1, apto 12",
       .landmark = "foo"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT,
         .value = test_case.apartment,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_LANDMARK,
         .value = test_case.landmark,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_OVERFLOW_AND_LANDMARK,
         .value = test_case.overflow_and_landmark,
         .status = VerificationStatus::kFormatted},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseOverflowAndLandmarkBR) {
  AddressComponentsStore address =
      i18n_model_definition::CreateAddressComponentModel(
          AddressCountryCode("BR"));

  AddressLineParsingTestCase test_case = {
      .overflow_and_landmark =
          "apto 12, 1 andar, referência: foo, something else",
      .floor = "1",
      .apartment = "apto 12",
      .apartment_type = "apto",
      .apartment_num = "12",
      .landmark = "foo"};

  const AddressComponentTestValues test_value = {
      {.type = ADDRESS_HOME_OVERFLOW_AND_LANDMARK,
       .value = test_case.overflow_and_landmark,
       .status = VerificationStatus::kObserved}};

  SetTestValues(address.Root(), test_value);

  const AddressComponentTestValues expectation = {
      {.type = ADDRESS_HOME_OVERFLOW_AND_LANDMARK,
       .value = test_case.overflow_and_landmark,
       .status = VerificationStatus::kObserved},
      {.type = ADDRESS_HOME_APT,
       .value = test_case.apartment,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT_TYPE,
       .value = test_case.apartment_type,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_APT_NUM,
       .value = test_case.apartment_num,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_FLOOR,
       .value = test_case.floor,
       .status = VerificationStatus::kParsed},
      {.type = ADDRESS_HOME_LANDMARK,
       .value = test_case.landmark,
       .status = VerificationStatus::kParsed}};
  VerifyTestValues(address.Root(), expectation);
}

TEST_F(AutofillStructuredAddress, ParseSubpremiseBR) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.subpremise = "apto 12, 1 andar",
       .floor = "1",
       .apartment = "apto 12",
       .apartment_type = "apto",
       .apartment_num = "12"},
      {.subpremise = "apto 12, andar 1",
       .floor = "1",
       .apartment = "apto 12",
       .apartment_type = "apto",
       .apartment_num = "12"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode("BR"));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT,
         .value = test_case.apartment,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed}};
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressDE) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples for Germany.
      {.country_code = "DE",
       .street_address = "Implerstr. 73a Obergeschoss 2 Wohnung 3",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a",
       .overflow = "Obergeschoss 2 Wohnung 3"},
      {.country_code = "DE",
       .street_address = "Implerstr. 73 OG 2",
       .street_location = "Implerstr. 73",
       .street_name = "Implerstr.",
       .house_number = "73",
       .overflow = "OG 2"},
      {.country_code = "DE",
       .street_address = "Implerstr. nummer 73 2. OG",
       .street_location = "Implerstr. nummer 73",
       .street_name = "Implerstr.",
       .house_number = "73",
       .overflow = "2. OG"},
      {.country_code = "DE",
       .street_address = "Implerstr. 73 abcdefg",
       .street_location = "Implerstr. 73",
       .street_name = "Implerstr.",
       .house_number = "73",
       .overflow = "abcdefg"},
      {.country_code = "DE",
       .street_address = "Implerstr. nummer 73\nRückgebäude",
       .street_location = "Implerstr. nummer 73",
       .street_name = "Implerstr.",
       .house_number = "73",
       .overflow = "Rückgebäude"},
      {.country_code = "DE",
       .street_address = "Implerstr. nummer 73\nRückgebäude\nExtra info",
       .street_location = "Implerstr. nummer 73",
       .street_name = "Implerstr.",
       .house_number = "73",
       .overflow = "Rückgebäude\nExtra info"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetLocationDE) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples for Germany.
      {.country_code = "DE",
       .street_location = "Erika-Mann-Str. 3",
       .street_name = "Erika-Mann-Str.",
       .house_number = "3"},
      {.country_code = "DE",
       .street_location = "Implerstr. 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "DE",
       .street_location = "Implerstr. no 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "DE",
       .street_location = "Implerstr. °73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "DE",
       .street_location = "Implerstr. Nummer 73a",
       .street_name = "Implerstr.",
       .house_number = "73a"},
      {.country_code = "DE",
       .street_location = "Implerstr. 10/12",
       .street_name = "Implerstr.",
       .house_number = "10/12"},
      {.country_code = "DE",
       .street_location = "Implerstr. Nummer 10 - 12",
       .street_name = "Implerstr.",
       .house_number = "10 - 12"},
      {.country_code = "DE",
       .street_location = "Implerstr. 73 a",
       .street_name = "Implerstr.",
       .house_number = "73 a"},
      {.country_code = "DE",
       .street_location = "Implerstr Nr 8",
       .street_name = "Implerstr",
       .house_number = "8"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseSubpremiseAU) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of subpremise(in-building-location) for Australia.
      {.country_code = "AU",
       .subpremise = "Apartment 75",
       .apartment = "Apartment 75",
       .apartment_type = "Apartment",
       .apartment_num = "75"},
      {.country_code = "AU",
       .subpremise = "Apt. 75 Floor 7",
       .floor = "7",
       .apartment = "Apt. 75",
       .apartment_type = "Apt.",
       .apartment_num = "75"},
      {.country_code = "AU",
       .subpremise = "Unit 7 Level 8",
       .floor = "8",
       .apartment = "Unit 7",
       .apartment_type = "Unit",
       .apartment_num = "7"},
      {.country_code = "AU",
       .subpremise = "suite 5 fl 10",
       .floor = "10",
       .apartment = "suite 5",
       .apartment_type = "suite",
       .apartment_num = "5"},
      {.country_code = "AU",
       .subpremise = "ste 6 ug",
       .floor = "ug",
       .apartment = "ste 6",
       .apartment_type = "ste",
       .apartment_num = "6"},
      {.country_code = "AU", .subpremise = "level 8", .floor = "8"},
      {.country_code = "AU", .subpremise = "ug", .floor = "ug"},
      {.country_code = "AU",
       .subpremise = "suite 75 ug",
       .floor = "ug",
       .apartment = "suite 75",
       .apartment_type = "suite",
       .apartment_num = "75"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetLocationAU) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street locations (building-location) for Australia.
      {.country_code = "AU",
       .street_location = "16 Main Street",
       .street_name = "Main Street",
       .house_number = "16"},
      {.country_code = "AU",
       .street_location = "16A Main Street",
       .street_name = "Main Street",
       .house_number = "16A"},
      {.country_code = "AU",
       .street_location = "17-19 Main Street",
       .street_name = "Main Street",
       .house_number = "17-19"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressAU) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street addresses for Australia.
      {.country_code = "AU",
       .street_address = "16 Main Street",
       .street_location = "16 Main Street",
       .street_name = "Main Street",
       .house_number = "16"},
      {.country_code = "AU",
       .street_address = "16A Main Street",
       .street_location = "16A Main Street",
       .street_name = "Main Street",
       .house_number = "16A"},
      {.country_code = "AU",
       .street_address = "Unit 7 Level 8  189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .floor = "8",
       .apartment = "Unit 7",
       .apartment_type = "Unit",
       .apartment_num = "7"},
      {.country_code = "AU",
       .street_address = "ste 5 ug 16A Main Street",
       .street_location = "16A Main Street",
       .street_name = "Main Street",
       .house_number = "16A",
       .floor = "ug",
       .apartment = "ste 5",
       .apartment_type = "ste",
       .apartment_num = "5"},
      {.country_code = "AU",
       .street_address = "u 5 17-19 Main Street",
       .street_location = "17-19 Main Street",
       .street_name = "Main Street",
       .house_number = "17-19",
       .apartment = "u 5",
       .apartment_type = "u",
       .apartment_num = "5"},
      {.country_code = "AU",
       .street_address = "u 5 level 7 17-19 Main Street",
       .street_location = "17-19 Main Street",
       .street_name = "Main Street",
       .house_number = "17-19",
       .floor = "7",
       .apartment = "u 5",
       .apartment_type = "u",
       .apartment_num = "5"},
      {.country_code = "AU",
       .street_address = "floor 5 17-19 Main Street",
       .street_location = "17-19 Main Street",
       .street_name = "Main Street",
       .house_number = "17-19",
       .floor = "5"},
      {.country_code = "AU",
       .street_address = "ug 17-19 Main Street",
       .street_location = "17-19 Main Street",
       .street_name = "Main Street",
       .house_number = "17-19",
       .floor = "ug"},
      {.country_code = "AU",
       .street_address = "17-19 Main Street",
       .street_location = "17-19 Main Street",
       .street_name = "Main Street",
       .house_number = "17-19"},
      {.country_code = "AU",
       .street_address = "suite 5 fl 10  189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .floor = "10",
       .apartment = "suite 5",
       .apartment_type = "suite",
       .apartment_num = "5"},
      {.country_code = "AU",
       .street_address = "17/189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .apartment = "17",
       .apartment_num = "17"},
      {.country_code = "AU",
       .street_address = "17 / 189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .apartment = "17",
       .apartment_num = "17"},
      {.country_code = "AU",
       .street_address = "U 17  189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .apartment = "U 17",
       .apartment_type = "U",
       .apartment_num = "17"},
      {.country_code = "AU",
       .street_address = "Unit 17  189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .apartment = "Unit 17",
       .apartment_type = "Unit",
       .apartment_num = "17"},
      {.country_code = "AU",
       .street_address = "Apt 17  189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .apartment = "Apt 17",
       .apartment_type = "Apt",
       .apartment_num = "17"},
      {.country_code = "AU",
       .street_address = "Floor 10  189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .floor = "10"},
      {.country_code = "AU",
       .street_address = "suite 3\n fl. 7 189 Great Eastern Highway",
       .street_location = "189 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189",
       .floor = "7",
       .apartment = "suite 3",
       .apartment_type = "suite",
       .apartment_num = "3"},
      {.country_code = "AU",
       .street_address = "suite 3\n fl. 7 189-195 Great Eastern Highway",
       .street_location = "189-195 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189-195",
       .floor = "7",
       .apartment = "suite 3",
       .apartment_type = "suite",
       .apartment_num = "3"},
      {.country_code = "AU",
       .street_address = "unit 7 189-195 Great Eastern Highway",
       .street_location = "189-195 Great Eastern Highway",
       .street_name = "Great Eastern Highway",
       .house_number = "189-195",
       .apartment = "unit 7",
       .apartment_type = "unit",
       .apartment_num = "7"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = (ADDRESS_HOME_STREET_ADDRESS),
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, TestFormattingPL) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "PL",
       .street_address = "Jan Warsaw 9/10",
       .street_location = "Jan Warsaw 9/10",
       .street_name = "Jan Warsaw",
       .building_and_unit = "9/10",
       .house_number = "9",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "Warsaw 9/m. 10",
       .street_location = "Warsaw 9/m. 10",
       .street_name = "Warsaw",
       .building_and_unit = "9/m. 10",
       .house_number = "9",
       .apartment = "m. 10",
       .apartment_type = "m.",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "Warsaw 9",
       .street_location = "Warsaw 9",
       .street_name = "Warsaw",
       .building_and_unit = "9",
       .house_number = "9"},
      {.country_code = "PL",
       .street_address = "Warsaw 9A/10",
       .street_location = "Warsaw 9A/10",
       .street_name = "Warsaw",
       .building_and_unit = "9A/10",
       .house_number = "9A",
       .apartment = "10",
       .apartment_num = "10"}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
         .value = test_case.building_and_unit,
         .status = VerificationStatus::kFormatted}};
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseBuildingAndUnitPL) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of house number and apartment numbers for Poland.
      {.country_code = "PL",
       .building_and_unit = "9/10",
       .house_number = "9",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL", .building_and_unit = "9", .house_number = "9"},
      {.country_code = "PL",
       .building_and_unit = "9A/10",
       .house_number = "9A",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL", .building_and_unit = "9A", .house_number = "9A"},
      {.country_code = "PL",
       .building_and_unit = "9A m. 10",
       .house_number = "9A",
       .apartment = "m. 10",
       .apartment_type = "m.",
       .apartment_num = "10"},
      {.country_code = "PL",
       .building_and_unit = "9A/m.10",
       .house_number = "9A",
       .apartment = "m.10",
       .apartment_type = "m.",
       .apartment_num = "10"}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
         .value = test_case.building_and_unit,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
         .value = test_case.building_and_unit,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT,
         .value = test_case.apartment,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressPL) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street addresses for Poland.
      {.country_code = "PL",
       .street_address = "ul. Jan Warsaw 9/10",
       .street_location = "ul. Jan Warsaw 9/10",
       .street_name = "Jan Warsaw",
       .building_and_unit = "9/10",
       .house_number = "9",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "al. Warsaw 9/10",
       .street_location = "al. Warsaw 9/10",
       .street_name = "al. Warsaw",
       .building_and_unit = "9/10",
       .house_number = "9",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "Warsaw 9/10",
       .street_location = "Warsaw 9/10",
       .street_name = "Warsaw",
       .building_and_unit = "9/10",
       .house_number = "9",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "Warsaw 9",
       .street_location = "Warsaw 9",
       .street_name = "Warsaw",
       .building_and_unit = "9",
       .house_number = "9"},
      {.country_code = "PL",
       .street_address = "Warsaw 9A/10",
       .street_location = "Warsaw 9A/10",
       .street_name = "Warsaw",
       .building_and_unit = "9A/10",
       .house_number = "9A",
       .apartment = "10",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "pl Warsaw 9",
       .street_location = "pl Warsaw 9",
       .street_name = "pl Warsaw",
       .building_and_unit = "9",
       .house_number = "9"},
      {.country_code = "PL",
       .street_address = "pl Warsaw 9A",
       .street_location = "pl Warsaw 9A",
       .street_name = "pl Warsaw",
       .building_and_unit = "9A",
       .house_number = "9A"},
      {.country_code = "PL",
       .street_address = "aleja Warsaw 9A",
       .street_location = "aleja Warsaw 9A",
       .street_name = "aleja Warsaw",
       .building_and_unit = "9A",
       .house_number = "9A"},
      {.country_code = "PL",
       .street_address = "ul. Warsaw 9A m. 10",
       .street_location = "ul. Warsaw 9A m. 10",
       .street_name = "Warsaw",
       .building_and_unit = "9A m. 10",
       .house_number = "9A",
       .apartment = "m. 10",
       .apartment_type = "m.",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "ul. Warsaw 9A/m.10",
       .street_location = "ul. Warsaw 9A/m.10",
       .street_name = "Warsaw",
       .building_and_unit = "9A/m.10",
       .house_number = "9A",
       .apartment = "m.10",
       .apartment_type = "m.",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "Ulubiona 9A/m.10",
       .street_location = "Ulubiona 9A/m.10",
       .street_name = "Ulubiona",
       .building_and_unit = "9A/m.10",
       .house_number = "9A",
       .apartment = "m.10",
       .apartment_type = "m.",
       .apartment_num = "10"},
      {.country_code = "PL",
       .street_address = "ul.Ulubiona 9A/m.10",
       .street_location = "ul.Ulubiona 9A/m.10",
       .street_name = "Ulubiona",
       .building_and_unit = "9A/m.10",
       .house_number = "9A",
       .apartment = "m.10",
       .apartment_type = "m.",
       .apartment_num = "10"}
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = (ADDRESS_HOME_STREET_ADDRESS),
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
         .value = test_case.building_and_unit,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT,
         .value = test_case.apartment,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_TYPE,
         .value = test_case.apartment_type,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, TestFormattingIT) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II 30",
       .street_location = "Corso Vittorio Emanuele II 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = ""},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II 30, Scala A Interno 4",
       .street_location = "Corso Vittorio Emanuele II 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = "Scala A Interno 4"},
      {.country_code = "IT",
       .street_address = "Piazza Roma 15, Appartamento 3",
       .street_location = "Piazza Roma 15",
       .street_name = "Piazza Roma",
       .house_number = "15",
       .overflow = "Appartamento 3"},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II, Scala A Interno 4",
       .street_location = "Corso Vittorio Emanuele II",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "",
       .overflow = "Scala A Interno 4"},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II",
       .street_location = "Corso Vittorio Emanuele II",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "",
       .overflow = ""}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kObserved}};
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetLocationIT) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples for Italy.
      {.country_code = "IT",
       .street_location = "Via Nazionale 50",
       .street_name = "Via Nazionale",
       .house_number = "50"},
      {.country_code = "IT",
       .street_location = "Via Nazionale 73a",
       .street_name = "Via Nazionale",
       .house_number = "73a"},
      {.country_code = "IT",
       .street_location = "Via Nazionale, 73a",
       .street_name = "Via Nazionale",
       .house_number = "73a"},
      {.country_code = "IT",
       .street_location = "Via Nazionale no 73a",
       .street_name = "Via Nazionale",
       .house_number = "73a"},
      {.country_code = "IT",
       .street_location = "Via Nazionale °50",
       .street_name = "Via Nazionale",
       .house_number = "50"},
      {.country_code = "IT",
       .street_location = "Via Nazionale numero 50",
       .street_name = "Via Nazionale",
       .house_number = "50"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressIT) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street addresses for Italy.
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II 30",
       .street_location = "Corso Vittorio Emanuele II 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = ""},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II, 30",
       .street_location = "Corso Vittorio Emanuele II, 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = ""},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II 30 Scala A Interno 4",
       .street_location = "Corso Vittorio Emanuele II 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = "Scala A Interno 4"},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II 30, Scala A Interno 4",
       .street_location = "Corso Vittorio Emanuele II 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = "Scala A Interno 4"},
      {.country_code = "IT",
       .street_address = "Corso Vittorio Emanuele II 30, Scala A, Interno 4",
       .street_location = "Corso Vittorio Emanuele II 30",
       .street_name = "Corso Vittorio Emanuele II",
       .house_number = "30",
       .overflow = "Scala A, Interno 4"},
      {.country_code = "IT",
       .street_address = "Piazza Roma 15, Appartamento 3",
       .street_location = "Piazza Roma 15",
       .street_name = "Piazza Roma",
       .house_number = "15",
       .overflow = "Appartamento 3"},
      {.country_code = "IT",
       .street_address = "Piazza Roma numero 73 Palazzo 12, Piano 3",
       .street_location = "Piazza Roma numero 73",
       .street_name = "Piazza Roma",
       .house_number = "73",
       .overflow = "Palazzo 12, Piano 3"},
      {.country_code = "IT",
       .street_address = "Piazza Roma nr 73",
       .street_location = "Piazza Roma nr 73",
       .street_name = "Piazza Roma",
       .house_number = "73",
       .overflow = ""},
      {.country_code = "IT",
       .street_address = "Casella Postale 1234 abcdefg",
       .street_location = "Casella Postale 1234",
       .street_name = "Casella Postale",
       .house_number = "1234",
       .overflow = "abcdefg"},
      {.country_code = "IT",
       .street_address = "Casella Postale, 1234 abcdefg",
       .street_location = "Casella Postale, 1234",
       .street_name = "Casella Postale",
       .house_number = "1234",
       .overflow = "abcdefg"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = (ADDRESS_HOME_STREET_ADDRESS),
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetLocationFR) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street locations (building-location) for France.
      {.country_code = "FR",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661"},
      {.country_code = "FR",
       .street_location = "16A Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "16A"},
      {.country_code = "FR",
       .street_location = "17-19 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "17-19"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressFR) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street addresses for France.
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661"},
      {.country_code = "FR",
       .street_address = "16A Place Charles de Gaulle",
       .street_location = "16A Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "16A"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle, Appartement 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "Appartement 36"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle\n Appartement 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "Appartement 36"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle,Appartement 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "Appartement 36"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle, App 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "App 36"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle, Appt 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "Appt 36"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle, App. 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "App. 36"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle, Appt. 36",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "Appt. 36"},
      {.country_code = "FR",
       .street_address = "58 rue du Gue Jacquet\nAppartement 1",
       .street_location = "58 rue du Gue Jacquet",
       .street_name = "rue du Gue Jacquet",
       .house_number = "58",
       .overflow = "Appartement 1"},
      {.country_code = "FR",
       .street_address = "58 rue du Gue Jacquet, App 1",
       .street_location = "58 rue du Gue Jacquet",
       .street_name = "rue du Gue Jacquet",
       .house_number = "58",
       .overflow = "App 1"},
      {.country_code = "FR",
       .street_address = "58 rue du Gue Jacquet,App. 1",
       .street_location = "58 rue du Gue Jacquet",
       .street_name = "rue du Gue Jacquet",
       .house_number = "58",
       .overflow = "App. 1"},
      {.country_code = "FR",
       .street_address = "1661 Place Charles de Gaulle, Floor 5, Apartment 2",
       .street_location = "1661 Place Charles de Gaulle",
       .street_name = "Place Charles de Gaulle",
       .house_number = "1661",
       .overflow = "Floor 5, Apartment 2"},
      {.country_code = "FR",
       .street_address = "58 rue du Gue Jacquet\nFloor 5, Apartment 2",
       .street_location = "58 rue du Gue Jacquet",
       .street_name = "rue du Gue Jacquet",
       .house_number = "58",
       .overflow = "Floor 5, Apartment 2"},
      {.country_code = "FR",
       .street_address = "58 rue du Gue Jacquet\nFloor 5 Apartment 2",
       .street_location = "58 rue du Gue Jacquet",
       .street_name = "rue du Gue Jacquet",
       .house_number = "58",
       .overflow = "Floor 5 Apartment 2"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = (ADDRESS_HOME_STREET_ADDRESS),
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_OVERFLOW,
         .value = test_case.overflow,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, TestFormattingNL) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "NL",
       .street_address = "Molstraat 9-A",
       .street_location = "Molstraat 9-A",
       .street_name = "Molstraat",
       .building_and_unit = "9-A",
       .house_number = "9",
       .apartment = "A",
       .apartment_num = "A"},
      {.country_code = "NL",
       .street_address = "Molstraat 9",
       .street_location = "Molstraat 9",
       .street_name = "Molstraat",
       .building_and_unit = "9",
       .house_number = "9"},
      {.country_code = "NL",
       .street_address = "Molstraat",
       .street_location = "Molstraat",
       .street_name = "Molstraat"},
      {.country_code = "NL",
       .street_address = "Molstraat A",
       .street_location = "Molstraat A",
       .street_name = "Molstraat",
       .building_and_unit = "A",
       .apartment = "A",
       .apartment_num = "A"}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
         .value = test_case.building_and_unit,
         .status = VerificationStatus::kFormatted}};
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ParseStreetAddressNL) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Examples of street addresses for the Netherlands.
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12A",
       .street_location = "Nieuwe Hoogstraat 12A",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12A",
       .house_number = "12",
       .apartment = "A",
       .apartment_num = "A"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12-A",
       .street_location = "Nieuwe Hoogstraat 12-A",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12-A",
       .house_number = "12",
       .apartment = "A",
       .apartment_num = "A"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12, A",
       .street_location = "Nieuwe Hoogstraat 12, A",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12, A",
       .house_number = "12",
       .apartment = "A",
       .apartment_num = "A"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12 A",
       .street_location = "Nieuwe Hoogstraat 12 A",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12 A",
       .house_number = "12",
       .apartment = "A",
       .apartment_num = "A"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12/6",
       .street_location = "Nieuwe Hoogstraat 12/6",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12/6",
       .house_number = "12",
       .apartment = "6",
       .apartment_num = "6"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12-bis",
       .street_location = "Nieuwe Hoogstraat 12-bis",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12-bis",
       .house_number = "12",
       .apartment = "bis",
       .apartment_num = "bis"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12bis",
       .street_location = "Nieuwe Hoogstraat 12bis",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12bis",
       .house_number = "12",
       .apartment = "bis",
       .apartment_num = "bis"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12-III",
       .street_location = "Nieuwe Hoogstraat 12-III",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12-III",
       .house_number = "12",
       .apartment = "III",
       .apartment_num = "III"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12II",
       .street_location = "Nieuwe Hoogstraat 12II",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12II",
       .house_number = "12",
       .apartment = "II",
       .apartment_num = "II"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12",
       .street_location = "Nieuwe Hoogstraat 12",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12",
       .house_number = "12"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat 12\nB",
       .street_location = "Nieuwe Hoogstraat 12\nB",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12\nB",
       .house_number = "12",
       .apartment = "B",
       .apartment_num = "B"},
      {.country_code = "NL",
       .street_address = "Nieuwe Hoogstraat\n12B",
       .street_location = "Nieuwe Hoogstraat\n12B",
       .street_name = "Nieuwe Hoogstraat",
       .building_and_unit = "12B",
       .house_number = "12",
       .apartment = "B",
       .apartment_num = "B"},
      {.country_code = "NL",
       .street_address = "Kon. Emmaplein 12 B01",
       .street_location = "Kon. Emmaplein 12 B01",
       .street_name = "Kon. Emmaplein",
       .building_and_unit = "12 B01",
       .house_number = "12",
       .apartment = "B01",
       .apartment_num = "B01"},
      {.country_code = "NL",
       .street_address = "Severenstraat 146A02",
       .street_location = "Severenstraat 146A02",
       .street_name = "Severenstraat",
       .building_and_unit = "146A02",
       .house_number = "146",
       .apartment = "A02",
       .apartment_num = "A02"},
      {.country_code = "NL",
       .street_address = "Kagerstraat 5-F 4",
       .street_location = "Kagerstraat 5-F 4",
       .street_name = "Kagerstraat",
       .building_and_unit = "5-F 4",
       .house_number = "5",
       .apartment = "F 4",
       .apartment_num = "F 4"},
      {.country_code = "NL",
       .street_address = "Severenstraat 146A-02",
       .street_location = "Severenstraat 146A-02",
       .street_name = "Severenstraat",
       .building_and_unit = "146A-02",
       .house_number = "146",
       .apartment = "A-02",
       .apartment_num = "A-02"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = (ADDRESS_HOME_STREET_ADDRESS),
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
         .value = test_case.building_and_unit,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT,
         .value = test_case.apartment,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

// Tests formatting of Colombian street addresses from structured components.
TEST_F(AutofillStructuredAddress, TestFormattingCO) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "CO",
       .street_address = "Calle 100 # 15-20",
       .street_location = "Calle 100 # 15-20",
       .street_name = "Calle 100",
       .house_number = "15-20"},
      {.country_code = "CO",
       .street_address = "Carrera 43A # 1 Sur-220, Piso 4, Apto 402",
       .street_location = "Carrera 43A # 1 Sur-220",
       .street_name = "Carrera 43A",
       .house_number = "1 Sur-220",
       .subpremise = "Piso 4, Apto 402",
       .floor = "4",
       .apartment_num = "Apto 402"},
      {.country_code = "CO",
       .street_address = "Carrera 43A # 1 Sur-220, 402",
       .street_location = "Carrera 43A # 1 Sur-220",
       .street_name = "Carrera 43A",
       .house_number = "1 Sur-220",
       .subpremise = "402",
       .apartment_num = "402"},
      {.country_code = "CO",
       .street_address = "Calle 53 # 14-28, Apto 302\n"
                         "entre Carrera 14 y Carrera 15\n"
                         "Frente al parque",
       .street_location = "Calle 53 # 14-28",
       .street_name = "Calle 53",
       .house_number = "14-28",
       .subpremise = "Apto 302",
       .apartment_num = "Apto 302",
       .landmark = "Frente al parque",
       .cross_streets = "entre Carrera 14 y Carrera 15",
       .cross_streets_1 = "Carrera 14",
       .cross_streets_2 = "Carrera 15"},
      {.country_code = "CO",
       .street_address = "Carrera 9 # 93-40, Piso 8, Oficina 802\n"
                         "entre Calle 93 y Calle 94\n"
                         "Edificio Centro Empresarial Chicó",
       .street_location = "Carrera 9 # 93-40",
       .street_name = "Carrera 9",
       .house_number = "93-40",
       .subpremise = "Piso 8, Oficina 802",
       .floor = "8",
       .apartment_num = "Oficina 802",
       .landmark = "Edificio Centro Empresarial Chicó",
       .cross_streets = "entre Calle 93 y Calle 94",
       .cross_streets_1 = "Calle 93",
       .cross_streets_2 = "Calle 94"},
      {.country_code = "CO",
       .street_address = "Calle 72",
       .street_location = "Calle 72",
       .street_name = "Calle 72"}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_1,
         .value = test_case.cross_streets_1,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_2,
         .value = test_case.cross_streets_2,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_LANDMARK,
         .value = test_case.landmark,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_BETWEEN_STREETS,
         .value = test_case.cross_streets,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_1,
         .value = test_case.cross_streets_1,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_2,
         .value = test_case.cross_streets_2,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_LANDMARK,
         .value = test_case.landmark,
         .status = VerificationStatus::kObserved}};
    VerifyTestValues(address.Root(), expectation);
  }
}

// Tests parsing of Colombian street addresses into structured components.
TEST_F(AutofillStructuredAddress, ParseStreetAddressCO) {
  std::vector<AddressLineParsingTestCase> test_cases = {
      // Formatted street addresses from TestFormattingCO (round-trip).
      {.country_code = "CO",
       .street_address = "Calle 100 # 15-20",
       .street_location = "Calle 100 # 15-20",
       .street_name = "Calle 100",
       .house_number = "15-20"},
      {.country_code = "CO",
       .street_address = "Carrera 43A # 1 Sur-220, Piso 4, Apto 402",
       .street_location = "Carrera 43A # 1 Sur-220",
       .street_name = "Carrera 43A",
       .house_number = "1 Sur-220",
       .subpremise = "Piso 4, Apto 402",
       .floor = "4",
       .apartment_num = "Apto 402"},
      {.country_code = "CO",
       .street_address = "Carrera 43A # 1 Sur-220, 402",
       .street_location = "Carrera 43A # 1 Sur-220",
       .street_name = "Carrera 43A",
       .house_number = "1 Sur-220",
       .subpremise = "402",
       .apartment_num = "402"},
      {.country_code = "CO",
       .street_address = "Calle 53 # 14-28, Apto 302\n"
                         "entre Carrera 14 y Carrera 15\n"
                         "Frente al parque",
       .street_location = "Calle 53 # 14-28",
       .street_name = "Calle 53",
       .house_number = "14-28",
       .subpremise = "Apto 302",
       .apartment_num = "Apto 302",
       .landmark = "Frente al parque",
       .cross_streets = "entre Carrera 14 y Carrera 15",
       .cross_streets_1 = "Carrera 14",
       .cross_streets_2 = "Carrera 15"},
      {.country_code = "CO",
       .street_address = "Carrera 9 # 93-40, Piso 8, Oficina 802\n"
                         "entre Calle 93 y Calle 94\n"
                         "Edificio Centro Empresarial Chicó",
       .street_location = "Carrera 9 # 93-40",
       .street_name = "Carrera 9",
       .house_number = "93-40",
       .subpremise = "Piso 8, Oficina 802",
       .floor = "8",
       .apartment_num = "Oficina 802",
       .landmark = "Edificio Centro Empresarial Chicó",
       .cross_streets = "entre Calle 93 y Calle 94",
       .cross_streets_1 = "Calle 93",
       .cross_streets_2 = "Calle 94"},
      {.country_code = "CO",
       .street_address = "Calle 72",
       .street_location = "Calle 72",
       .street_name = "Calle 72"},
      // Canonical, optional subset, layout permutation and local idiom cases.
      {.country_code = "CO",
       .street_address = "Carrera 7 # 70-52, Piso 8, Apto 801 Torre B\n"
                         "entre Calle 71 y Calle 72\n"
                         "Edificio Granahorrar",
       .street_location = "Carrera 7 # 70-52",
       .street_name = "Carrera 7",
       .house_number = "70-52",
       .subpremise = "Piso 8, Apto 801 Torre B",
       .floor = "8",
       .apartment_num = "Apto 801 Torre B",
       .landmark = "Edificio Granahorrar",
       .cross_streets = "entre Calle 71 y Calle 72",
       .cross_streets_1 = "Calle 71",
       .cross_streets_2 = "Calle 72"},
      {.country_code = "CO",
       .street_address = "Calle 10 # 42-28, Piso 4, Oficina 408\n"
                         "entre Carrera 43 y Carrera 43A\n"
                         "Frente al Parque de El Poblado",
       .street_location = "Calle 10 # 42-28",
       .street_name = "Calle 10",
       .house_number = "42-28",
       .subpremise = "Piso 4, Oficina 408",
       .floor = "4",
       .apartment_num = "Oficina 408",
       .landmark = "Frente al Parque de El Poblado",
       .cross_streets = "entre Carrera 43 y Carrera 43A",
       .cross_streets_1 = "Carrera 43",
       .cross_streets_2 = "Carrera 43A"},
      {.country_code = "CO",
       .street_address = "Avenida Santander # 58-32, Piso 1, Local 103\n"
                         "entre Calle 59 y Calle 60\n"
                         "Junto al Batallón Ayacucho",
       .street_location = "Avenida Santander # 58-32",
       .street_name = "Avenida Santander",
       .house_number = "58-32",
       .subpremise = "Piso 1, Local 103",
       .floor = "1",
       .apartment_num = "Local 103",
       .landmark = "Junto al Batallón Ayacucho",
       .cross_streets = "entre Calle 59 y Calle 60",
       .cross_streets_1 = "Calle 59",
       .cross_streets_2 = "Calle 60"},
      {.country_code = "CO",
       .street_address = "Transversal 39A # 72-15, Piso 3, Consultorio 302\n"
                         "entre Circular 4 y Circular 5\n"
                         "Cerca a la Universidad Pontificia Bolivariana",
       .street_location = "Transversal 39A # 72-15",
       .street_name = "Transversal 39A",
       .house_number = "72-15",
       .subpremise = "Piso 3, Consultorio 302",
       .floor = "3",
       .apartment_num = "Consultorio 302",
       .landmark = "Cerca a la Universidad Pontificia Bolivariana",
       .cross_streets = "entre Circular 4 y Circular 5",
       .cross_streets_1 = "Circular 4",
       .cross_streets_2 = "Circular 5"},
      {.country_code = "CO",
       .street_address = "Diagonal 40A # 13-25, Piso 6, Interior 1 Apto 604\n"
                         "entre Carrera 14 y Carrera 15\n"
                         "Detrás de la Parroquia Santa Teresita",
       .street_location = "Diagonal 40A # 13-25",
       .street_name = "Diagonal 40A",
       .house_number = "13-25",
       .subpremise = "Piso 6, Interior 1 Apto 604",
       .floor = "6",
       .apartment_num = "Interior 1 Apto 604",
       .landmark = "Detrás de la Parroquia Santa Teresita",
       .cross_streets = "entre Carrera 14 y Carrera 15",
       .cross_streets_1 = "Carrera 14",
       .cross_streets_2 = "Carrera 15"},
      {.country_code = "CO",
       .street_address = "Autopista Norte # 106-25",
       .street_location = "Autopista Norte # 106-25",
       .street_name = "Autopista Norte",
       .house_number = "106-25"},
      {.country_code = "CO",
       .street_address = "Avenida 4 Norte # 10N-45\n"
                         "entre Calle 10 Norte y Calle 11 Norte",
       .street_location = "Avenida 4 Norte # 10N-45",
       .street_name = "Avenida 4 Norte",
       .house_number = "10N-45",
       .cross_streets = "entre Calle 10 Norte y Calle 11 Norte",
       .cross_streets_1 = "Calle 10 Norte",
       .cross_streets_2 = "Calle 11 Norte"},
      {.country_code = "CO",
       .street_address = "Carrera 53 # 82-86\n"
                         "Frente al Centro Comercial Viva",
       .street_location = "Carrera 53 # 82-86",
       .street_name = "Carrera 53",
       .house_number = "82-86",
       .landmark = "Frente al Centro Comercial Viva"},
      {.country_code = "CO",
       .street_address = "Avenida Calle 26 # 69-76, Piso 7, Oficina 704\n"
                         "con Carrera 68",
       .street_location = "Avenida Calle 26 # 69-76",
       .street_name = "Avenida Calle 26",
       .house_number = "69-76",
       .subpremise = "Piso 7, Oficina 704",
       .floor = "7",
       .apartment_num = "Oficina 704",
       .cross_streets = "con Carrera 68",
       .cross_streets_1 = "Carrera 68"},
      {.country_code = "CO",
       .street_address = "Urbanización Torres del Parque\n"
                         "Carrera 5 # 26-50, Bloque 3 Apto 402, Piso 4\n"
                         "entre Calle 26 y Calle 27",
       .street_location = "Carrera 5 # 26-50",
       .street_name = "Carrera 5",
       .house_number = "26-50",
       .subpremise = "Bloque 3 Apto 402, Piso 4",
       .floor = "4",
       .apartment_num = "Bloque 3 Apto 402",
       .landmark = "Urbanización Torres del Parque",
       .cross_streets = "entre Calle 26 y Calle 27",
       .cross_streets_1 = "Calle 26",
       .cross_streets_2 = "Calle 27"},
      {.country_code = "CO",
       .street_address = "Carrera 54 # 72-142 Local 102 Piso 1\n"
                         "con Calle 74",
       .street_location = "Carrera 54 # 72-142",
       .street_name = "Carrera 54",
       .house_number = "72-142",
       .subpremise = "Local 102 Piso 1",
       .floor = "1",
       .apartment_num = "Local 102",
       .cross_streets = "con Calle 74",
       .cross_streets_1 = "Calle 74"},
      {.country_code = "CO",
       .street_address = "Avenida 6 Norte # 35N-24\n"
                         "Piso 3, Oficina 305\n"
                         "Cerca al Centro Comercial Chipichape",
       .street_location = "Avenida 6 Norte # 35N-24",
       .street_name = "Avenida 6 Norte",
       .house_number = "35N-24",
       .subpremise = "Piso 3, Oficina 305",
       .floor = "3",
       .apartment_num = "Oficina 305",
       .landmark = "Cerca al Centro Comercial Chipichape"},
      {.country_code = "CO",
       .street_address = "Calle 33 # 78-45 entre Carrera 78 y Carrera 79\n"
                         "Apto 302, Piso 3\n"
                         "Diagonal a la Parroquia Santa Gema",
       .street_location = "Calle 33 # 78-45",
       .street_name = "Calle 33",
       .house_number = "78-45",
       .subpremise = "Apto 302, Piso 3",
       .floor = "3",
       .apartment_num = "Apto 302",
       .landmark = "Diagonal a la Parroquia Santa Gema",
       .cross_streets = "entre Carrera 78 y Carrera 79",
       .cross_streets_1 = "Carrera 78",
       .cross_streets_2 = "Carrera 79"},
      {.country_code = "CO",
       .street_address = "Carrera 8A entre Calle 12 y Calle 13\n"
                         "Piso 2, Consultorio 204\n"
                         "Edificio Manuel Murillo Toro",
       .street_location = "Carrera 8A",
       .street_name = "Carrera 8A",
       .subpremise = "Piso 2, Consultorio 204",
       .floor = "2",
       .apartment_num = "Consultorio 204",
       .landmark = "Edificio Manuel Murillo Toro",
       .cross_streets = "entre Calle 12 y Calle 13",
       .cross_streets_1 = "Calle 12",
       .cross_streets_2 = "Calle 13"},
      {.country_code = "CO",
       .street_address = "Kra. 100 No. 11-60 Torre 2 Apto 503\n"
                         "con Cl. 13\n"
                         "Frente a la Universidad del Valle",
       .street_location = "Kra. 100 No. 11-60",
       .street_name = "Kra. 100",
       .house_number = "11-60",
       .subpremise = "Torre 2 Apto 503",
       .apartment_num = "Torre 2 Apto 503",
       .landmark = "Frente a la Universidad del Valle",
       .cross_streets = "con Cl. 13",
       .cross_streets_1 = "Cl. 13"},
      {.country_code = "CO",
       .street_address = "Cq. 73B # 39B-45/51, Cons. 302\n"
                         "esquina Av. Nutibara\n"
                         "Junto al Parque de Laureles",
       .street_location = "Cq. 73B # 39B-45/51",
       .street_name = "Cq. 73B",
       .house_number = "39B-45/51",
       .subpremise = "Cons. 302",
       .apartment_num = "Cons. 302",
       .landmark = "Junto al Parque de Laureles",
       .cross_streets = "esquina Av. Nutibara",
       .cross_streets_1 = "Av. Nutibara"},
      {.country_code = "CO",
       .street_address = "Carrera 7 # 70-52\n"
                         "esquina con Calle 72",
       .street_location = "Carrera 7 # 70-52",
       .street_name = "Carrera 7",
       .house_number = "70-52",
       .cross_streets = "esquina con Calle 72",
       .cross_streets_1 = "Calle 72"},
      {.country_code = "CO",
       .street_address = "Ak. 7 No. 116-50, Piso 2, Local 208\n"
                         "entre Cl. 116 y Cl. 117\n"
                         "Cerca a la Fundación Santa Fe",
       .street_location = "Ak. 7 No. 116-50",
       .street_name = "Ak. 7",
       .house_number = "116-50",
       .subpremise = "Piso 2, Local 208",
       .floor = "2",
       .apartment_num = "Local 208",
       .landmark = "Cerca a la Fundación Santa Fe",
       .cross_streets = "entre Cl. 116 y Cl. 117",
       .cross_streets_1 = "Cl. 116",
       .cross_streets_2 = "Cl. 117"},
      // Confounders, diacritics, casing and irregular whitespace.
      {.country_code = "CO",
       .street_address = "Calle 72 # 11-86, Piso 3, Oficina 301\n"
                         "Por favor entregar en portería a nombre de Andrés "
                         "Pérez",
       .street_location = "Calle 72 # 11-86",
       .street_name = "Calle 72",
       .house_number = "11-86",
       .subpremise = "Piso 3, Oficina 301",
       .floor = "3",
       .apartment_num = "Oficina 301"},
      {.country_code = "CO",
       .street_address = "Carrera 13 # 38-47, Apto 201\n"
                         "Medellín, Antioquia 050021",
       .street_location = "Carrera 13 # 38-47",
       .street_name = "Carrera 13",
       .house_number = "38-47",
       .subpremise = "Apto 201",
       .apartment_num = "Apto 201"},
      {.country_code = "CO",
       .street_address = "Diagonal 75B # 32A-18\n"
                         "entre Transversal 33 y Transversal 34\n"
                         "Timbre 201 no funciona",
       .street_location = "Diagonal 75B # 32A-18",
       .street_name = "Diagonal 75B",
       .house_number = "32A-18",
       .cross_streets = "entre Transversal 33 y Transversal 34",
       .cross_streets_1 = "Transversal 33",
       .cross_streets_2 = "Transversal 34"},
      {.country_code = "CO",
       .street_address = "Calle 48 # 65-30, Casa 12\n"
                         "Junto a la estación Suramericana\n"
                         "Ref: Pedido 552109",
       .street_location = "Calle 48 # 65-30",
       .street_name = "Calle 48",
       .house_number = "65-30",
       .subpremise = "Casa 12",
       .apartment_num = "Casa 12",
       .landmark = "Junto a la estación Suramericana"},
      {.country_code = "CO",
       .street_address = "Diagonal 40A # 13-25, Piso 6, Interior 1 Apto 604\n"
                         "entre Carrera 14 y Carrera 15\n"
                         "Detras de la Parroquia Santa Teresita",
       .street_location = "Diagonal 40A # 13-25",
       .street_name = "Diagonal 40A",
       .house_number = "13-25",
       .subpremise = "Piso 6, Interior 1 Apto 604",
       .floor = "6",
       .apartment_num = "Interior 1 Apto 604",
       .landmark = "Detras de la Parroquia Santa Teresita",
       .cross_streets = "entre Carrera 14 y Carrera 15",
       .cross_streets_1 = "Carrera 14",
       .cross_streets_2 = "Carrera 15"},
      {.country_code = "CO",
       .street_address = "CARRERA 7 # 70-52, PISO 8, APTO 801 TORRE B\n"
                         "ENTRE CALLE 71 Y CALLE 72\n"
                         "EDIFICIO GRANAHORRAR",
       .street_location = "CARRERA 7 # 70-52",
       .street_name = "CARRERA 7",
       .house_number = "70-52",
       .subpremise = "PISO 8, APTO 801 TORRE B",
       .floor = "8",
       .apartment_num = "APTO 801 TORRE B",
       .landmark = "EDIFICIO GRANAHORRAR",
       .cross_streets = "ENTRE CALLE 71 Y CALLE 72",
       .cross_streets_1 = "CALLE 71",
       .cross_streets_2 = "CALLE 72"},
      {.country_code = "CO",
       .street_address = "  Carrera 7 # 70-52,  Piso 8, Apto 801 Torre B\n"
                         "entre Calle 71 y Calle 72\n"
                         "Edificio Granahorrar ",
       .street_location = "Carrera 7 # 70-52",
       .street_name = "Carrera 7",
       .house_number = "70-52",
       .subpremise = "Piso 8, Apto 801 Torre B",
       .floor = "8",
       .apartment_num = "Apto 801 Torre B",
       .landmark = "Edificio Granahorrar",
       .cross_streets = "entre Calle 71 y Calle 72",
       .cross_streets_1 = "Calle 71",
       .cross_streets_2 = "Calle 72"},
      // Compound apartment and tower orderings.
      {.country_code = "CO",
       .street_address = "Calle 100 #15-20, Apto 1 Torre 2",
       .street_location = "Calle 100 #15-20",
       .street_name = "Calle 100",
       .house_number = "15-20",
       .subpremise = "Apto 1 Torre 2",
       .apartment_num = "Apto 1 Torre 2"},
      {.country_code = "CO",
       .street_address = "Calle 100 #15-20, Apto 1, Torre 2",
       .street_location = "Calle 100 #15-20",
       .street_name = "Calle 100",
       .house_number = "15-20",
       .subpremise = "Apto 1, Torre 2",
       .apartment_num = "Apto 1, Torre 2"},
      {.country_code = "CO",
       .street_address = "Carrera 15 #85-30, Torre 2, Apto 503",
       .street_location = "Carrera 15 #85-30",
       .street_name = "Carrera 15",
       .house_number = "85-30",
       .subpremise = "Torre 2, Apto 503",
       .apartment_num = "Torre 2, Apto 503"}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_ADDRESS,
         .value = test_case.street_address,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_STREET_LOCATION,
         .value = test_case.street_location,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_STREET_NAME,
         .value = test_case.street_name,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_HOUSE_NUMBER,
         .value = test_case.house_number,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_SUBPREMISE,
         .value = test_case.subpremise,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_FLOOR,
         .value = test_case.floor,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_APT_NUM,
         .value = test_case.apartment_num,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_BETWEEN_STREETS,
         .value = test_case.cross_streets,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_1,
         .value = test_case.cross_streets_1,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_BETWEEN_STREETS_2,
         .value = test_case.cross_streets_2,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_LANDMARK,
         .value = test_case.landmark,
         .status = VerificationStatus::kParsed}};
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ZipCodeParsing) {
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAutofillSupportSplitZipCode};
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "US",
       .zip = "90210-5555",
       .zip_prefix = "90210",
       .zip_suffix = "5555"},
      {.country_code = "US",
       .zip = "90210 - 5555",
       .zip_prefix = "90210",
       .zip_suffix = "5555"},
      {.country_code = "US",
       .zip = "902105555",
       .zip_prefix = "90210",
       .zip_suffix = "5555"},
      {.country_code = "US",
       .zip = "90210",
       .zip_prefix = "90210",
       .zip_suffix = ""},
      {.country_code = "US",
       .zip = "90210-55",
       .zip_prefix = "90210-55",
       .zip_suffix = ""},
      {.country_code = "CA",
       .zip = "K1A 0B1",
       .zip_prefix = "K1A",
       .zip_suffix = "0B1"},
      {.country_code = "CA",
       .zip = "K1A0B1",
       .zip_prefix = "K1A",
       .zip_suffix = "0B1"},
      {.country_code = "CA",
       .zip = "M5V 2T6",
       .zip_prefix = "M5V",
       .zip_suffix = "2T6"},
      {.country_code = "GB",
       .zip = "SW1A 0AA",
       .zip_prefix = "SW1A",
       .zip_suffix = "0AA"},
      {.country_code = "JP",
       .zip = "163-8001",
       .zip_prefix = "163",
       .zip_suffix = "8001"},
      {.country_code = "JP",
       .zip = "1638001",
       .zip_prefix = "163",
       .zip_suffix = "8001"},
      {.country_code = "JP",
       .zip = "〒163-8001",
       .zip_prefix = "163",
       .zip_suffix = "8001"},
      {.country_code = "JP",
       .zip = "〒 163-8001",
       .zip_prefix = "163",
       .zip_suffix = "8001"},
      {.country_code = "JP",
       .zip = "〒1638001",
       .zip_prefix = "163",
       .zip_suffix = "8001"},
      {.country_code = "JP",
       .zip = "１６３－８００１",
       .zip_prefix = "１６３",
       .zip_suffix = "８００１"},
      {.country_code = "JP",
       .zip = "〒１６３－８００１",
       .zip_prefix = "１６３",
       .zip_suffix = "８００１"},
      {.country_code = "PL",
       .zip = "00-843",
       .zip_prefix = "00",
       .zip_suffix = "843"},
      {.country_code = "PL",
       .zip = "00843",
       .zip_prefix = "00",
       .zip_suffix = "843"},
      {.country_code = "PL",
       .zip = "00-950",
       .zip_prefix = "00",
       .zip_suffix = "950"},
      {.country_code = "NL",
       .zip = "1234 AB",
       .zip_prefix = "1234",
       .zip_suffix = "AB"},
      {.country_code = "NL",
       .zip = "1234AB",
       .zip_prefix = "1234",
       .zip_suffix = "AB"},
      {.country_code = "BR",
       .zip = "12345-678",
       .zip_prefix = "12345",
       .zip_suffix = "678"},
      {.country_code = "BR",
       .zip = "12345678",
       .zip_prefix = "12345",
       .zip_suffix = "678"},
  };

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP,
         .value = test_case.zip,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);
    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP,
         .value = test_case.zip,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP_PREFIX,
         .value = test_case.zip_prefix,
         .status = VerificationStatus::kParsed},
        {.type = ADDRESS_HOME_ZIP_SUFFIX,
         .value = test_case.zip_suffix,
         .status = VerificationStatus::kParsed},
    };
    VerifyTestValues(address.Root(), expectation);
  }
}

TEST_F(AutofillStructuredAddress, ZipCodeFormatting) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillSupportSplitZipCode},
      /*disabled_features=*/{features::kAutofillUseINAddressModel});
  std::vector<AddressLineParsingTestCase> test_cases = {
      {.country_code = "US",
       .zip = "94043-4100",
       .zip_prefix = "94043",
       .zip_suffix = "4100"},
      {.country_code = "US",
       .zip = "94043",
       .zip_prefix = "94043",
       .zip_suffix = ""},
      {.country_code = "US",
       .zip = "4100",
       .zip_prefix = "",
       .zip_suffix = "4100"},
      {.country_code = "US", .zip = "", .zip_prefix = "", .zip_suffix = ""},
      {.country_code = "JP",
       .zip = "163-8001",
       .zip_prefix = "163",
       .zip_suffix = "8001"},
      {.country_code = "CA",
       .zip = "K1A 0B1",
       .zip_prefix = "K1A",
       .zip_suffix = "0B1"},
      {.country_code = "NL",
       .zip = "1234 AB",
       .zip_prefix = "1234",
       .zip_suffix = "AB"},
      {.country_code = "BR",
       .zip = "01311-000",
       .zip_prefix = "01311",
       .zip_suffix = "000"},
      {.country_code = "PT",
       .zip = "1000-001",
       .zip_prefix = "1000",
       .zip_suffix = "001"},
      {.country_code = "GB",
       .zip = "SW1A 1AA",
       .zip_prefix = "SW1A",
       .zip_suffix = "1AA"},
      {.country_code = "IE",
       .zip = "D02 X285",
       .zip_prefix = "D02",
       .zip_suffix = "X285"},
      {.country_code = "SE",
       .zip = "114 55",
       .zip_prefix = "114",
       .zip_suffix = "55"},
      {.country_code = "IN",
       .zip = "110 001",
       .zip_prefix = "110",
       .zip_suffix = "001"}};

  for (const auto& test_case : test_cases) {
    AddressComponentsStore address =
        i18n_model_definition::CreateAddressComponentModel(
            AddressCountryCode(test_case.country_code));

    const AddressComponentTestValues test_value = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP_PREFIX,
         .value = test_case.zip_prefix,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP_SUFFIX,
         .value = test_case.zip_suffix,
         .status = VerificationStatus::kObserved}};

    SetTestValues(address.Root(), test_value);

    const AddressComponentTestValues expectation = {
        {.type = ADDRESS_HOME_COUNTRY,
         .value = test_case.country_code,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP,
         .value = test_case.zip,
         .status = VerificationStatus::kFormatted},
        {.type = ADDRESS_HOME_ZIP_PREFIX,
         .value = test_case.zip_prefix,
         .status = VerificationStatus::kObserved},
        {.type = ADDRESS_HOME_ZIP_SUFFIX,
         .value = test_case.zip_suffix,
         .status = VerificationStatus::kObserved}};
    VerifyTestValues(address.Root(), expectation);
  }
}

struct HouseNumberTestCase {
  std::u16string input;
  std::u16string expected;
};

class AutofillStructuredAddressHouseNumberTest
    : public AutofillStructuredAddress,
      public testing::WithParamInterface<HouseNumberTestCase> {};

// TODO(crbug.com/447111009) Reenable when fixed.
TEST_P(AutofillStructuredAddressHouseNumberTest,
       DISABLED_DiscardWhitespaceWhenNormalizingHouseNumber) {
  const HouseNumberTestCase& test_case = GetParam();

  AddressComponentsStore address =
      i18n_model_definition::CreateAddressComponentModel();
  AddressComponent* house_number_node =
      test_api(*address.Root()).GetNodeForType(ADDRESS_HOME_HOUSE_NUMBER);

  ASSERT_TRUE(house_number_node->SetValueForType(
      ADDRESS_HOME_HOUSE_NUMBER, test_case.input,
      VerificationStatus::kObserved));
  ASSERT_EQ(house_number_node->GetValue(), test_case.input);
  EXPECT_EQ(house_number_node->GetValueForComparisonForType(
                ADDRESS_HOME_HOUSE_NUMBER, house_number_node->GetCountryCode()),
            test_case.expected);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AutofillStructuredAddressHouseNumberTest,
    ::testing::ValuesIn<HouseNumberTestCase>(
        {{u" 123 ", u"123"},
         {u"123 A", u"123a"},
         {u"123   a", u"123a"},
         {u" 45 B ", u"45b"},
         {u"123", u"123"},
         {u"   ", u""},
         {u"apt. 123", u"apt123"},
         // Test cases below are considered equal because normalization removes
         // character such as "/", "-" and whitespaces. The risks of merging
         // profiles with "12/3" and "123" are considered acceptable as it
         // requires other profile fields to match as well. Such cases are
         // expected to be rare compared to the "123 A" and "123a".
         {u"12/3", u"123"},
         {u"12-3", u"123"}}));

struct MergeChildrenAndReformatTestCase {
  std::string country_code;
  AddressComponentTestValues old_address;
  AddressComponentTestValues new_address;
  AddressComponentTestValues expected_address;
};

class AutofillStructuredAddressMergeReformatTest
    : public AutofillStructuredAddress,
      public testing::WithParamInterface<MergeChildrenAndReformatTestCase> {};

// Tests that the merge and reformat logic works as expected for different
// countries.
// TODO(crbug.com/447111009) Reenable when fix is present.
TEST_P(AutofillStructuredAddressMergeReformatTest, DISABLED_MergeAndReformat) {
  const MergeChildrenAndReformatTestCase& test_case = GetParam();

  AddressComponentsStore older_address =
      i18n_model_definition::CreateAddressComponentModel(
          AddressCountryCode(test_case.country_code));
  SetTestValues(older_address.Root(), test_case.old_address);

  AddressComponentsStore newer_address =
      i18n_model_definition::CreateAddressComponentModel(
          AddressCountryCode(test_case.country_code));
  SetTestValues(newer_address.Root(), test_case.new_address);

  EXPECT_TRUE(
      older_address.Root()->IsMergeableWithComponent(*newer_address.Root()));
  older_address.Root()->MergeWithComponent(
      *newer_address.Root(), /*newer_was_more_recently_used=*/true);
  older_address.Root()->CompleteFullTree();
  VerifyTestValues(older_address.Root(), test_case.expected_address);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AutofillStructuredAddressMergeReformatTest,
    ::testing::Values<MergeChildrenAndReformatTestCase>(
        // The test case for DE address with the same verification statuses
        // where the new address overwrites the older and parent nodes
        // (ADDRESS_HOME_STREET_ADDRESS/ADDRESS_HOME_STREET_LOCATION) are
        // reformatted based on merged children.
        MergeChildrenAndReformatTestCase{
            .country_code = "DE",
            .old_address = {{.type = ADDRESS_HOME_STREET_NAME,
                             .value = "Main Street",
                             .status = VerificationStatus::kObserved},
                            {.type = ADDRESS_HOME_HOUSE_NUMBER,
                             .value = "123 A",
                             .status = VerificationStatus::kObserved}},
            .new_address = {{.type = ADDRESS_HOME_STREET_NAME,
                             .value = "Main Street",
                             .status = VerificationStatus::kObserved},
                            {.type = ADDRESS_HOME_HOUSE_NUMBER,
                             .value = "123A",
                             .status = VerificationStatus::kObserved}},
            .expected_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                                  .value = "Main Street 123A",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_LOCATION,
                                  .value = "Main Street 123A",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_NAME,
                                  .value = "Main Street",
                                  .status = VerificationStatus::kObserved},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER,
                                  .value = "123A",
                                  .status = VerificationStatus::kObserved}}},
        // The test case for AU, with a different formatting rule where
        // new address is user verified and the parent nodes are reformatted
        // based on merged children.
        MergeChildrenAndReformatTestCase{
            .country_code = "AU",
            .old_address = {{.type = ADDRESS_HOME_STREET_NAME,
                             .value = "Main Street",
                             .status = VerificationStatus::kObserved},
                            {.type = ADDRESS_HOME_HOUSE_NUMBER,
                             .value = "123/A",
                             .status = VerificationStatus::kObserved}},
            .new_address = {{.type = ADDRESS_HOME_STREET_NAME,
                             .value = "Main Street",
                             .status = VerificationStatus::kUserVerified},
                            {.type = ADDRESS_HOME_HOUSE_NUMBER,
                             .value = "123a",
                             .status = VerificationStatus::kUserVerified}},
            .expected_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                                  .value = "123a Main Street",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_LOCATION,
                                  .value = "123a Main Street",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_NAME,
                                  .value = "Main Street",
                                  .status = VerificationStatus::kUserVerified},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER,
                                  .value = "123a",
                                  .status =
                                      VerificationStatus::kUserVerified}}},
        // The test case for PL, to test the parsing correctly works for
        // child nodes of ADDRESS_HOME_STREET_LOCATION and where the new address
        // is user verified.
        MergeChildrenAndReformatTestCase{
            .country_code = "PL",
            .old_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                             .value = "al. Jana Pawla 10 A / 123",
                             .status = VerificationStatus::kObserved}},
            .new_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                             .value = "al. Jana Pawla 10A/123",
                             .status = VerificationStatus::kUserVerified}},
            .expected_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                                  .value = "al. Jana Pawla 10A/123",
                                  .status = VerificationStatus::kUserVerified},
                                 {.type = ADDRESS_HOME_STREET_LOCATION,
                                  .value = "al. Jana Pawla 10A/123",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_NAME,
                                  .value = "al. Jana Pawla",
                                  .status = VerificationStatus::kParsed},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
                                  .value = "10A/123",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER,
                                  .value = "10A",
                                  .status = VerificationStatus::kParsed},
                                 {.type = ADDRESS_HOME_APT,
                                  .value = "123",
                                  .status = VerificationStatus::kParsed}}},
        // The test case for NL, to test the parsing and formatting correctly
        // works for child nodes of ADDRESS_HOME_STREET_LOCATION and where the
        // new address is user verified.
        MergeChildrenAndReformatTestCase{
            .country_code = "NL",
            .old_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                             .value = "Severenstraat 146A02",
                             .status = VerificationStatus::kObserved}},
            .new_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                             .value = "Severenstraat 146-A02",
                             .status = VerificationStatus::kUserVerified}},
            .expected_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                                  .value = "Severenstraat 146-A02",
                                  .status = VerificationStatus::kUserVerified},
                                 {.type = ADDRESS_HOME_STREET_LOCATION,
                                  .value = "Severenstraat 146-A02",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_NAME,
                                  .value = "Severenstraat",
                                  .status = VerificationStatus::kParsed},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER_AND_APT,
                                  .value = "146-A02",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER,
                                  .value = "146",
                                  .status = VerificationStatus::kParsed},
                                 {.type = ADDRESS_HOME_APT,
                                  .value = "A02",
                                  .status = VerificationStatus::kParsed}}},
        // The test case for XX, to test that kDefault merge mode works as
        // expected with token equivalent values.
        MergeChildrenAndReformatTestCase{
            .country_code = "XX",
            .old_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                             .value = "Main Street 123A",
                             .status = VerificationStatus::kObserved}},
            .new_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                             .value = "Main Street 123A",
                             .status = VerificationStatus::kObserved}},
            .expected_address = {{.type = ADDRESS_HOME_STREET_ADDRESS,
                                  .value = "Main Street 123A",
                                  .status = VerificationStatus::kObserved},
                                 {.type = ADDRESS_HOME_STREET_LOCATION,
                                  .value = "Main Street 123A",
                                  .status = VerificationStatus::kFormatted},
                                 {.type = ADDRESS_HOME_STREET_NAME,
                                  .value = "Main Street",
                                  .status = VerificationStatus::kParsed},
                                 {.type = ADDRESS_HOME_HOUSE_NUMBER,
                                  .value = "123A",
                                  .status = VerificationStatus::kParsed}}}));

}  // namespace

}  // namespace autofill
