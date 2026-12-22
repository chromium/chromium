// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/format_macros.h"
#include "base/i18n/language_tag.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_i18n_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_comparator.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_test_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/data_quality/addresses/profile_token_quality.h"
#include "components/autofill/core/browser/data_quality/addresses/profile_token_quality_test_api.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/geo/autofill_country.h"
#include "components/autofill/core/browser/geo/country_data.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/test_profiles.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_field_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)

#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/autofill/android/main_autofill_jni_headers/AutofillProfile_jni.h"

#endif  // BUILDFLAG(IS_ANDROID)

namespace autofill {

using base::UTF8ToUTF16;
using testing::IsEmpty;
using ObservationType = ProfileTokenQuality::ObservationType;

namespace {

using ProfileMergeResult = AutofillProfile::ProfileMergeResult;

std::u16string GetSuggestionLabel(AutofillProfile* profile) {
  return AutofillProfile::CreateDifferentiatingLabels(
      base::span_from_ref(profile),
      base::i18n::GetKnownLanguageTag("en-US"))[0];
}

void SetupTestProfile(AutofillProfile& profile) {
  profile.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetProfileInfo(&profile, test::SetProfileInfoOptionsBuilder()
                                     .with_first_name("Marion")
                                     .with_middle_name("Mitchell")
                                     .with_last_name("Morrison")
                                     .with_email("marion@me.xyz")
                                     .with_company("Fox")
                                     .with_address1("123 Zoo St.")
                                     .with_address2("unit 5")
                                     .with_city("Hollywood")
                                     .with_state("CA")
                                     .with_zipcode("91601")
                                     .with_country("US")
                                     .with_phone("12345678910")
                                     .Build());
}

std::vector<const AutofillProfile*> ToRawPointerVector(
    const std::vector<std::unique_ptr<AutofillProfile>>& list) {
  std::vector<const AutofillProfile*> result;
  for (const auto& item : list) {
    result.push_back(item.get());
  }
  return result;
}

class AutofillProfileTest : public testing::Test {
 public:
  void SetUp() override {
    // Advance the mock clock to a fixed, arbitrary, somewhat recent date.
    base::Time year2020;
    ASSERT_TRUE(base::Time::FromString("01/01/20", &year2020));
    task_environment_.FastForwardBy(year2020 - base::Time::Now());
  }

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

// Tests different possibilities for summary string generation.
// Based on existence of first name, last name, and address line 1.
TEST_F(AutofillProfileTest, PreviewSummaryString) {
  // Case 0/null: ""
  AutofillProfile profile0(i18n_model_definition::kLegacyHierarchyCountryCode);
  // Empty profile - nothing to update.
  std::u16string summary0 = GetSuggestionLabel(&profile0);
  EXPECT_EQ(summary0, std::u16string());

  // Case 0a/empty name and address, so the first two fields of the rest of the
  // data is used: "Hollywood, CA"
  AutofillProfile profile00(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile00, test::SetProfileInfoOptionsBuilder()
                                       .with_email("johnwayne@me.xyz")
                                       .with_company("Fox")
                                       .with_city("Hollywood")
                                       .with_state("CA")
                                       .with_zipcode("91601")
                                       .with_country("US")
                                       .with_phone("16505678910")
                                       .Build());
  std::u16string summary00 = GetSuggestionLabel(&profile00);
  EXPECT_EQ(summary00, u"Hollywood, CA");

  // Case 1: "<address>" without line 2.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_address1("123 Zoo St.")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary1 = GetSuggestionLabel(&profile1);
  EXPECT_EQ(summary1, u"123 Zoo St., Hollywood");

  // Case 1a: "<address>" with line 2.
  AutofillProfile profile1a(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1a, test::SetProfileInfoOptionsBuilder()
                                       .with_email("johnwayne@me.xyz")
                                       .with_company("Fox")
                                       .with_address1("123 Zoo St.")
                                       .with_address2("unit 5")
                                       .with_city("Hollywood")
                                       .with_state("CA")
                                       .with_zipcode("91601")
                                       .with_country("US")
                                       .with_phone("16505678910")
                                       .Build());
  std::u16string summary1a = GetSuggestionLabel(&profile1a);
  EXPECT_EQ(summary1a,
            base::FeatureList::IsEnabled(
                features::kAutofillFixLabelGenerationForStreetAddress)
                ? u"123 Zoo St., unit 5, Hollywood"
                : u"123 Zoo St., unit 5");

  // Case 2: "<lastname>"
  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                      .with_middle_name("Mitchell")
                                      .with_last_name("Morrison")
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary2 = GetSuggestionLabel(&profile2);
  // Summary includes full name, to the maximal extent available.
  EXPECT_EQ(summary2, u"Mitchell Morrison, Hollywood");

  // Case 3: "<lastname>, <address>"
  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile3, test::SetProfileInfoOptionsBuilder()
                                      .with_middle_name("Mitchell")
                                      .with_last_name("Morrison")
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_address1("123 Zoo St.")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary3 = GetSuggestionLabel(&profile3);
  EXPECT_EQ(summary3, u"Mitchell Morrison, 123 Zoo St.");

  // Case 4: "<firstname>"
  AutofillProfile profile4(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile4, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Marion")
                                      .with_middle_name("Mitchell")
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary4 = GetSuggestionLabel(&profile4);
  EXPECT_EQ(summary4, u"Marion Mitchell, Hollywood");

  // Case 5: "<firstname>, <address>"
  AutofillProfile profile5(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile5, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Marion")
                                      .with_middle_name("Mitchell")
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_address1("123 Zoo St.")
                                      .with_address2("unit 5")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary5 = GetSuggestionLabel(&profile5);
  EXPECT_EQ(summary5, base::FeatureList::IsEnabled(
                          features::kAutofillFixLabelGenerationForStreetAddress)
                          ? u"Marion Mitchell, 123 Zoo St., unit 5"
                          : u"Marion Mitchell, 123 Zoo St.");

  // Case 6: "<firstname> <lastname>"
  AutofillProfile profile6(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile6, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Marion")
                                      .with_middle_name("Mitchell")
                                      .with_last_name("Morrison")
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary6 = GetSuggestionLabel(&profile6);
  EXPECT_EQ(summary6, u"Marion Mitchell Morrison, Hollywood");

  // Case 7: "<firstname> <lastname>, <address>"
  AutofillProfile profile7(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile7, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Marion")
                                      .with_middle_name("Mitchell")
                                      .with_last_name("Morrison")
                                      .with_email("johnwayne@me.xyz")
                                      .with_company("Fox")
                                      .with_address1("123 Zoo St.")
                                      .with_address2("unit 5")
                                      .with_city("Hollywood")
                                      .with_state("CA")
                                      .with_zipcode("91601")
                                      .with_country("US")
                                      .with_phone("16505678910")
                                      .Build());
  std::u16string summary7 = GetSuggestionLabel(&profile7);
  EXPECT_EQ(summary7, base::FeatureList::IsEnabled(
                          features::kAutofillFixLabelGenerationForStreetAddress)
                          ? u"Marion Mitchell Morrison, 123 Zoo St., unit 5"
                          : u"Marion Mitchell Morrison, 123 Zoo St.");

  // Case 7a: "<firstname> <lastname>, <address>" - same as #7, except for
  // e-mail.
  AutofillProfile profile7a(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile7a, test::SetProfileInfoOptionsBuilder()
                                       .with_first_name("Marion")
                                       .with_middle_name("Mitchell")
                                       .with_last_name("Morrison")
                                       .with_email("marion@me.xyz")
                                       .with_company("Fox")
                                       .with_address1("123 Zoo St.")
                                       .with_address2("unit 5")
                                       .with_city("Hollywood")
                                       .with_state("CA")
                                       .with_zipcode("91601")
                                       .with_country("US")
                                       .with_phone("16505678910")
                                       .Build());
  std::vector<const AutofillProfile*> profiles;
  profiles.push_back(&profile7);
  profiles.push_back(&profile7a);
  std::vector<std::u16string> labels =
      AutofillProfile::CreateDifferentiatingLabels(
          profiles, base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(profiles.size(), labels.size());
  summary7 = labels[0];
  std::u16string summary7a = labels[1];
  EXPECT_EQ(
      summary7,
      base::FeatureList::IsEnabled(
          features::kAutofillFixLabelGenerationForStreetAddress)
          ? u"Marion Mitchell Morrison, 123 Zoo St., unit 5, johnwayne@me.xyz"
          : u"Marion Mitchell Morrison, 123 Zoo St., johnwayne@me.xyz");
  EXPECT_EQ(
      summary7a,
      base::FeatureList::IsEnabled(
          features::kAutofillFixLabelGenerationForStreetAddress)
          ? u"Marion Mitchell Morrison, 123 Zoo St., unit 5, marion@me.xyz"
          : u"Marion Mitchell Morrison, 123 Zoo St., marion@me.xyz");
}

TEST_F(AutofillProfileTest, AdjustInferredLabels) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("johndoe@hades.com")
                                              .with_company("Underworld")
                                              .with_address1("666 Erebus St.")
                                              .with_city("Elysium")
                                              .with_state("CA")
                                              .with_zipcode("91111")
                                              .with_country("US")
                                              .with_phone("16502111111")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[1].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("Jane")
                                              .with_last_name("Doe")
                                              .with_email("janedoe@tertium.com")
                                              .with_company("Pluto Inc.")
                                              .with_address1("123 Letha Shore.")
                                              .with_city("Dis")
                                              .with_state("CA")
                                              .with_zipcode("91222")
                                              .with_country("US")
                                              .with_phone("12345678910")
                                              .Build());
  std::vector<std::u16string> labels =
      AutofillProfile::CreateDifferentiatingLabels(
          ToRawPointerVector(profiles),
          base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 2U);
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St.");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore.");

  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[2].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("johndoe@tertium.com")
                                              .with_company("Underworld")
                                              .with_address1("666 Erebus St.")
                                              .with_city("Elysium")
                                              .with_state("CA")
                                              .with_zipcode("91111")
                                              .with_country("US")
                                              .with_phone("16502111111")
                                              .Build());
  labels = AutofillProfile::CreateDifferentiatingLabels(
      ToRawPointerVector(profiles), base::i18n::GetKnownLanguageTag("en-US"));

  // Profile 0 and 2 inferred label now includes an e-mail.
  ASSERT_EQ(labels.size(), 3U);
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St., johndoe@hades.com");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore.");
  EXPECT_EQ(labels[2], u"John Doe, 666 Erebus St., johndoe@tertium.com");

  profiles.resize(2);

  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[2].get(),
                       test::SetProfileInfoOptionsBuilder()
                           .with_first_name("John")
                           .with_last_name("Doe")
                           .with_email("johndoe@hades.com")
                           .with_company("Underworld")
                           .with_address1("666 Erebus St.")
                           .with_city("Elysium")
                           .with_state("CO")  // State is different
                           .with_zipcode("91111")
                           .with_country("US")
                           .with_phone("16502111111")
                           .Build());

  labels = AutofillProfile::CreateDifferentiatingLabels(
      ToRawPointerVector(profiles), base::i18n::GetKnownLanguageTag("en-US"));

  // Profile 0 and 2 inferred label now includes a state.
  ASSERT_EQ(labels.size(), 3U);
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St., CA");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore.");
  EXPECT_EQ(labels[2], u"John Doe, 666 Erebus St., CO");

  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[3].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("johndoe@hades.com")
                                              .with_company("Underworld")
                                              .with_address1("666 Erebus St.")
                                              .with_city("Elysium")
                                              .with_state("CO")
                                              .with_zipcode("91111")
                                              .with_country("US")
                                              .with_phone("16504444444")
                                              .Build());

  labels = AutofillProfile::CreateDifferentiatingLabels(
      ToRawPointerVector(profiles), base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 4U);
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St., CA");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore.");
  EXPECT_EQ(labels[2], u"John Doe, 666 Erebus St., CO, 16502111111");
  // This one differs from other ones by unique phone, so no need for extra
  // information.
  EXPECT_EQ(labels[3], u"John Doe, 666 Erebus St., CO, 16504444444");

  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[4].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("johndoe@styx.com")
                                              .with_company("Underworld")
                                              .with_address1("666 Erebus St.")
                                              .with_city("Elysium")
                                              .with_state("CO")
                                              .with_zipcode("91111")
                                              .with_country("US")
                                              .with_phone("16504444444")
                                              .Build());

  labels = AutofillProfile::CreateDifferentiatingLabels(
      ToRawPointerVector(profiles), base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 5U);
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St., CA");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore.");
  EXPECT_EQ(labels[2],
            u"John Doe, 666 Erebus St., CO, johndoe@hades.com, 16502111111");
  EXPECT_EQ(labels[3],
            u"John Doe, 666 Erebus St., CO, johndoe@hades.com, 16504444444");
  // This one differs from other ones by unique e-mail, so no need for extra
  // information.
  EXPECT_EQ(labels[4], u"John Doe, 666 Erebus St., CO, johndoe@styx.com");
}

TEST_F(AutofillProfileTest, CreateInferredLabelsI18n_CH) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles.back().get(),
                       test::SetProfileInfoOptionsBuilder()
                           .with_first_name("H.")
                           .with_middle_name("R.")
                           .with_last_name("Giger")
                           .with_email("hrgiger@beispiel.com")
                           .with_company("Beispiel Inc")
                           .with_address1("Brandschenkestrasse 110")
                           .with_city("Zurich")
                           .with_zipcode("8002")
                           .with_country("CH")
                           .with_phone("+41 44-668-1800")
                           .Build());
  profiles.back()->set_language_code("de_CH");
  static constexpr auto kExpectedLabels = std::to_array<std::u16string_view>(
      {u"", u"H. R. Giger", u"H. R. Giger, Brandschenkestrasse 110",
       u"H. R. Giger, Brandschenkestrasse 110, Zurich",
       u"H. R. Giger, Brandschenkestrasse 110, CH-8002 Zurich",
       u"Beispiel Inc, H. R. Giger, Brandschenkestrasse 110, CH-8002 Zurich",
       u"Beispiel Inc, H. R. Giger, Brandschenkestrasse 110, CH-8002 Zurich, "
       u"Switzerland",
       u"Beispiel Inc, H. R. Giger, Brandschenkestrasse 110, CH-8002 Zurich, "
       u"Switzerland, hrgiger@beispiel.com",
       u"Beispiel Inc, H. R. Giger, Brandschenkestrasse 110, CH-8002 Zurich, "
       u"Switzerland, hrgiger@beispiel.com, +41 44-668-1800"});

  for (size_t i = 0; i < kExpectedLabels.size(); ++i) {
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles),
        /*suggested_fields=*/std::nullopt, /*excluded_fields=*/{},
        /*minimal_fields_shown=*/i, base::i18n::GetKnownLanguageTag("en-US"));
    ASSERT_FALSE(labels.empty());
    EXPECT_EQ(kExpectedLabels[i], labels.back());
  }
}

TEST_F(AutofillProfileTest, CreateInferredLabelsI18n_FR) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles.back().get(),
                       test::SetProfileInfoOptionsBuilder()
                           .with_first_name("Antoine")
                           .with_last_name("de Saint-Exupéry")
                           .with_email("antoine@exemple.com")
                           .with_company("Exemple Inc")
                           .with_address1("8 Rue de Londres")
                           .with_city("Paris")
                           .with_zipcode("75009")
                           .with_country("FR")
                           .with_phone("+33 (0) 1 42 68 53 00")
                           .Build());
  profiles.back()->set_language_code("fr_FR");
  static constexpr auto kExpectedLabels = std::to_array<std::u16string_view>(
      {u"", u"Antoine de Saint-Exupéry",
       u"Antoine de Saint-Exupéry, 8 Rue de Londres",
       u"Antoine de Saint-Exupéry, 8 Rue de Londres, Paris",
       u"Antoine de Saint-Exupéry, 8 Rue de Londres, 75009 Paris",
       u"Exemple Inc, Antoine de Saint-Exupéry, 8 Rue de Londres, 75009 Paris",
       u"Exemple Inc, Antoine de Saint-Exupéry, 8 Rue de Londres, 75009 Paris, "
       u"France",
       u"Exemple Inc, Antoine de Saint-Exupéry, 8 Rue de Londres, 75009 Paris, "
       u"France, antoine@exemple.com",
       u"Exemple Inc, Antoine de Saint-Exupéry, 8 Rue de Londres, 75009 Paris, "
       u"France, antoine@exemple.com, +33 (0) 1 42 68 53 00",
       u"Exemple Inc, Antoine de Saint-Exupéry, 8 Rue de Londres, 75009 Paris, "
       u"France, antoine@exemple.com, +33 (0) 1 42 68 53 00"});

  for (size_t i = 0; i < kExpectedLabels.size(); ++i) {
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles),
        /*suggested_fields=*/std::nullopt, /*excluded_fields=*/{},
        /*minimal_fields_shown=*/i, base::i18n::GetKnownLanguageTag("en-US"));
    ASSERT_FALSE(labels.empty());
    EXPECT_EQ(kExpectedLabels[i], labels.back());
  }
}

TEST_F(AutofillProfileTest, CreateInferredLabelsI18n_KR) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles.back().get(),
                       test::SetProfileInfoOptionsBuilder()
                           .with_first_name("Park")
                           .with_last_name("Jae-sang")
                           .with_email("park@yeleul.com")
                           .with_company("Yeleul Inc")
                           .with_address1("Gangnam Finance Center")
                           .with_address2("152 Teheran-ro")
                           .with_city("Gangnam-Gu")
                           .with_state("Seoul")
                           .with_zipcode("135-984")
                           .with_country("KR")
                           .with_phone("+82-2-531-9000")
                           .Build());
  profiles.back()->set_language_code("ko_Latn");
  profiles.back()->SetInfo(ADDRESS_HOME_DEPENDENT_LOCALITY, u"Yeoksam-Dong",
                           base::i18n::GetKnownLanguageTag("en-US"));
  static constexpr auto kExpectedLabelsOld = std::to_array<std::u16string_view>(
      {u"", u"Park Jae-sang", u"Park Jae-sang, Gangnam Finance Center",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong, "
       u"Gangnam-Gu",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong, "
       u"Gangnam-Gu, Seoul",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong, "
       u"Gangnam-Gu, Seoul, 135-984",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea, "
       u"park@yeleul.com",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea, "
       u"park@yeleul.com, +82-2-531-9000"});
  static constexpr auto kExpectedLabelsNew = std::to_array<std::u16string_view>(
      {u"", u"Park Jae-sang",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong, "
       u"Gangnam-Gu",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong, "
       u"Gangnam-Gu, Seoul",
       u"Park Jae-sang, Gangnam Finance Center, 152 Teheran-ro, Yeoksam-Dong, "
       u"Gangnam-Gu, Seoul, 135-984",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea, "
       u"park@yeleul.com",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea, "
       u"park@yeleul.com, +82-2-531-9000",
       u"Park Jae-sang, Yeleul Inc, Gangnam Finance Center, 152 Teheran-ro, "
       u"Yeoksam-Dong, Gangnam-Gu, Seoul, 135-984, South Korea, "
       u"park@yeleul.com, +82-2-531-9000"});
  base::span<const std::u16string_view> expected_labels =
      base::FeatureList::IsEnabled(
          features::kAutofillFixLabelGenerationForStreetAddress)
          ? kExpectedLabelsNew
          : kExpectedLabelsOld;

  for (size_t i = 0; i < expected_labels.size(); ++i) {
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles),
        /*suggested_fields=*/std::nullopt, /*excluded_fields=*/{},
        /*minimal_fields_shown=*/i, base::i18n::GetKnownLanguageTag("en-US"));
    ASSERT_FALSE(labels.empty());
    EXPECT_EQ(expected_labels[i], labels.back());
  }
}

TEST_F(AutofillProfileTest, CreateInferredLabelsI18n_JP_Latn) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles.back().get(),
                       test::SetProfileInfoOptionsBuilder()
                           .with_first_name("Miku")
                           .with_last_name("Hatsune")
                           .with_email("miku@rei.com")
                           .with_company("Rei Inc")
                           .with_address1("Roppongi Hills Mori Tower")
                           .with_address2("6-10-1 Roppongi, Minato-ku")
                           .with_state("Tokyo")
                           .with_zipcode("106-6126")
                           .with_country("JP")
                           .with_phone("+81-3-6384-9000")
                           .Build());
  profiles.back()->set_language_code("ja_Latn");
  static constexpr auto kExpectedLabelsOld = std::to_array<std::u16string_view>(
      {u"", u"Miku Hatsune", u"Miku Hatsune, Roppongi Hills Mori Tower",
       u"Miku Hatsune, Roppongi Hills Mori Tower, 6-10-1 Roppongi, Minato-ku",
       u"Miku Hatsune, Roppongi Hills Mori Tower, 6-10-1 Roppongi, Minato-ku, "
       u"Tokyo",
       u"Miku Hatsune, Roppongi Hills Mori Tower, 6-10-1 Roppongi, Minato-ku, "
       u"Tokyo, 106-6126",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan, miku@rei.com",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan, miku@rei.com, +81-3-6384-9000"});
  static constexpr auto kExpectedLabelsNew = std::to_array<std::u16string_view>(
      {u"", u"Miku Hatsune",
       u"Miku Hatsune, Roppongi Hills Mori Tower, 6-10-1 Roppongi, Minato-ku",
       u"Miku Hatsune, Roppongi Hills Mori Tower, 6-10-1 Roppongi, Minato-ku, "
       u"Tokyo",
       u"Miku Hatsune, Roppongi Hills Mori Tower, 6-10-1 Roppongi, Minato-ku, "
       u"Tokyo, 106-6126",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan, miku@rei.com",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan, miku@rei.com, +81-3-6384-9000",
       u"Miku Hatsune, Rei Inc, Roppongi Hills Mori Tower, 6-10-1 Roppongi, "
       u"Minato-ku, Tokyo, 106-6126, Japan, miku@rei.com, +81-3-6384-9000"});
  base::span<const std::u16string_view> expected_labels =
      base::FeatureList::IsEnabled(
          features::kAutofillFixLabelGenerationForStreetAddress)
          ? kExpectedLabelsNew
          : kExpectedLabelsOld;

  for (size_t i = 0; i < expected_labels.size(); ++i) {
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles),
        /*suggested_fields=*/std::nullopt, /*excluded_fields=*/{},
        /*minimal_fields_shown=*/i, base::i18n::GetKnownLanguageTag("en-US"));
    ASSERT_FALSE(labels.empty());
    EXPECT_EQ(expected_labels[i], labels.back());
  }
}

TEST_F(AutofillProfileTest, CreateInferredLabelsI18n_JP_ja) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles.back().get(),
                       test::SetProfileInfoOptionsBuilder()
                           .with_first_name("ミク")
                           .with_last_name("初音")
                           .with_email("miku@rei.com")
                           .with_company("例")
                           .with_address1("港区六本木ヒルズ森タワー")
                           .with_address2("六本木 6-10-1")
                           .with_state("東京都")
                           .with_zipcode("106-6126")
                           .with_country("JP")
                           .with_phone("03-6384-9000")
                           .Build());
  profiles.back()->set_language_code("ja_JP");
  static constexpr auto kExpectedLabelsOld = std::to_array<std::u16string_view>(
      {u"", u"初音ミク", u"港区六本木ヒルズ森タワー初音ミク",
       u"港区六本木ヒルズ森タワー六本木 6-10-1初音ミク",
       u"東京都港区六本木ヒルズ森タワー六本木 6-10-1初音ミク",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1初音ミク",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan, "
       u"miku@rei.com",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan, "
       u"miku@rei.com, 03-6384-9000"});
  static constexpr auto kExpectedLabelsNew = std::to_array<std::u16string_view>(
      {u"", u"初音ミク", u"港区六本木ヒルズ森タワー六本木 6-10-1初音ミク",
       u"東京都港区六本木ヒルズ森タワー六本木 6-10-1初音ミク",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1初音ミク",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan, "
       u"miku@rei.com",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan, "
       u"miku@rei.com, 03-6384-9000",
       u"〒106-6126東京都港区六本木ヒルズ森タワー六本木 6-10-1例初音ミク, "
       u"Japan, "
       u"miku@rei.com, 03-6384-9000"});
  base::span<const std::u16string_view> expected_labels =
      base::FeatureList::IsEnabled(
          features::kAutofillFixLabelGenerationForStreetAddress)
          ? kExpectedLabelsNew
          : kExpectedLabelsOld;

  for (size_t i = 0; i < expected_labels.size(); ++i) {
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles),
        /*suggested_fields=*/std::nullopt, /*excluded_fields=*/{},
        /*minimal_fields_shown=*/i, base::i18n::GetKnownLanguageTag("en-US"));
    ASSERT_FALSE(labels.empty());
    EXPECT_EQ(expected_labels[i], labels.back());
  }
}

TEST_F(AutofillProfileTest, CreateInferredLabels) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("johndoe@hades.com")
                                              .with_company("Underworld")
                                              .with_address1("666 Erebus St.")
                                              .with_city("Elysium")
                                              .with_state("CA")
                                              .with_zipcode("91111")
                                              .with_country("US")
                                              .with_phone("16502111111")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[1].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("Jane")
                                              .with_last_name("Doe")
                                              .with_email("janedoe@tertium.com")
                                              .with_company("Pluto Inc.")
                                              .with_address1("123 Letha Shore.")
                                              .with_city("Dis")
                                              .with_state("CA")
                                              .with_zipcode("91222")
                                              .with_country("US")
                                              .with_phone("12345678910")
                                              .Build());
  // Two fields at least - no filter.
  std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles),
      /*suggested_fields=*/std::nullopt,
      /*excluded_fields=*/{}, /*minimal_fields_shown=*/2,
      base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St.");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore.");

  // Three fields at least - no filter.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles),
      /*suggested_fields=*/std::nullopt,
      /*excluded_fields=*/{}, /*minimal_fields_shown=*/3,
      base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"John Doe, 666 Erebus St., Elysium");
  EXPECT_EQ(labels[1], u"Jane Doe, 123 Letha Shore., Dis");

  FieldTypeSet suggested_fields = {ADDRESS_HOME_CITY, ADDRESS_HOME_STATE,
                                   ADDRESS_HOME_ZIP};

  // Two fields at least, from suggested fields - no filter.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields,
      /*excluded_fields=*/{}, /*minimal_fields_shown=*/2,
      base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"Elysium 91111");
  EXPECT_EQ(labels[1], u"Dis 91222");

  // Three fields at least, from suggested fields - no filter.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields,
      /*excluded_fields=*/{},
      /*minimal_fields_shown=*/3, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"Elysium, CA 91111");
  EXPECT_EQ(labels[1], u"Dis, CA 91222");

  // Three fields at least, from suggested fields - but filter reduces available
  // fields to two.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields, {ADDRESS_HOME_ZIP},
      /*minimal_fields_shown=*/3, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"Elysium, CA");
  EXPECT_EQ(labels[1], u"Dis, CA");

  // In our implementation we always display NAME_FULL for all NAME* fields...
  suggested_fields = {NAME_MIDDLE};
  // One field at least, from suggested fields - no filter.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields,
      /*excluded_fields*/ {},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"John Doe");
  EXPECT_EQ(labels[1], u"Jane Doe");

  // One field at least, from suggested fields - filter the same as suggested
  // field.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields, {NAME_MIDDLE},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], std::u16string());
  EXPECT_EQ(labels[1], std::u16string());

  // In our implementation we always display NAME_FULL for NAME_MIDDLE_INITIAL
  suggested_fields = {NAME_MIDDLE};
  // One field at least, from suggested fields - no filter.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields,
      /*excluded_fields*/ {},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], u"John Doe");
  EXPECT_EQ(labels[1], u"Jane Doe");

  // One field at least, from suggested fields - filter same as the first non-
  // unknown suggested field.
  suggested_fields = {UNKNOWN_TYPE, NAME_FULL, ADDRESS_HOME_LINE1};
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields, {NAME_FULL},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], std::u16string(u"666 Erebus St."));
  EXPECT_EQ(labels[1], std::u16string(u"123 Letha Shore."));

  // No suggested fields, but non-unknown excluded field.
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles),
      /*suggested_fields=*/std::nullopt, {NAME_FULL},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(labels[0], std::u16string(u"666 Erebus St."));
  EXPECT_EQ(labels[1], std::u16string(u"123 Letha Shore."));
}

// Test that forms containing ADDRESS_HOME_STREET_ADDRESS or ADDRESS_HOME_LINE1
// prioritize showing the street address over the postal code in inferred
// labels.
TEST_F(AutofillProfileTest, CreateInferredLabels_StreetAddress) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_address1("666 Erebus St.")
                                              .with_address2("ACME Corp.")
                                              .with_city("Elysium")
                                              .with_zipcode("91111")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[1].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("Jane")
                                              .with_last_name("Doe")
                                              .with_address1("123 Letha Shore.")
                                              .with_city("Dis")
                                              .with_zipcode("91222")
                                              .Build());

  FieldTypeSet suggested_fields = {NAME_FIRST, NAME_LAST,
                                   ADDRESS_HOME_STREET_ADDRESS,
                                   ADDRESS_HOME_CITY, ADDRESS_HOME_ZIP};

  // When kAutofillFixLabelGenerationForStreetAddress is disabled, a form with
  // street address generates postal code as the inferred label.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kAutofillFixLabelGenerationForStreetAddress);
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles), suggested_fields, {NAME_FIRST},
        /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
    EXPECT_THAT(labels, testing::ElementsAre(u"91111", u"91222"));
  }

  // When kAutofillFixLabelGenerationForStreetAddress is enabled, a form with
  // street address generates street address as the inferred label.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        features::kAutofillFixLabelGenerationForStreetAddress);
    std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles), suggested_fields, {NAME_FIRST},
        /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
    EXPECT_THAT(labels, testing::ElementsAre(u"666 Erebus St., ACME Corp.",
                                             u"123 Letha Shore."));

    // A form with ADDRESS_HOME_LINE1 also generates street address line 1
    // as the inferred label.
    suggested_fields = {NAME_FIRST, NAME_LAST, ADDRESS_HOME_LINE1,
                        ADDRESS_HOME_CITY, ADDRESS_HOME_ZIP};
    labels = AutofillProfile::CreateInferredLabels(
        ToRawPointerVector(profiles), suggested_fields, {NAME_FIRST},
        /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
    EXPECT_THAT(labels,
                testing::ElementsAre(u"666 Erebus St.", u"123 Letha Shore."));
  }
}

// Test that we fall back to using the full name if there are no other
// distinguishing fields, but only if it makes sense given the suggested fields.
TEST_F(AutofillProfileTest, CreateInferredLabelsFallsBackToFullName) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("doe@example.com")
                                              .with_address1("88 Nowhere Ave.")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[1].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("Johnny")
                                              .with_middle_name("K")
                                              .with_last_name("Doe")
                                              .with_email("doe@example.com")
                                              .with_address1("88 Nowhere Ave.")
                                              .Build());

  // If the only name field in the suggested fields is the excluded field, we
  // should not fall back to the full name as a distinguishing field.
  FieldTypeSet suggested_fields = {NAME_LAST, ADDRESS_HOME_LINE1,
                                   EMAIL_ADDRESS};
  std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields, {NAME_LAST},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 2U);
  EXPECT_EQ(labels[0], u"88 Nowhere Ave.");
  EXPECT_EQ(labels[1], u"88 Nowhere Ave.");

  // Otherwise, we should.
  suggested_fields.insert(NAME_FIRST);
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields, {NAME_LAST},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 2U);
  EXPECT_EQ(labels[0], u"88 Nowhere Ave., John Doe");
  EXPECT_EQ(labels[1], u"88 Nowhere Ave., Johnny K Doe");
}

// Test that we do not show duplicate fields in the labels.
TEST_F(AutofillProfileTest, CreateInferredLabelsNoDuplicatedFields) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("doe@example.com")
                                              .with_address1("88 Nowhere Ave.")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[1].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("dojo@example.com")
                                              .with_address1("88 Nowhere Ave.")
                                              .Build());

  // If the only name field in the suggested fields is the excluded field, we
  // should not fall back to the full name as a distinguishing field.
  FieldTypeSet suggested_fields = {ADDRESS_HOME_LINE1, EMAIL_ADDRESS};
  std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields,
      /*excluded_fields=*/{}, /*minimal_fields_shown=*/2,
      base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 2U);
  EXPECT_EQ(labels[0], u"88 Nowhere Ave., doe@example.com");
  EXPECT_EQ(labels[1], u"88 Nowhere Ave., dojo@example.com");
}

// Make sure that empty fields are not treated as distinguishing fields.
TEST_F(AutofillProfileTest, CreateInferredLabelsSkipsEmptyFields) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("doe@example.com")
                                              .with_company("Gogole")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[1].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("doe@example.com")
                                              .with_company("Ggoole")
                                              .Build());
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[2].get(), test::SetProfileInfoOptionsBuilder()
                                           .with_first_name("John")
                                           .with_last_name("Doe")
                                           .with_email("john.doe@example.com")
                                           .with_company("Goolge")
                                           .Build());

  std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles),
      /*suggested_fields=*/std::nullopt,
      /*excluded_fields=*/{}, /*minimal_fields_shown=*/3,
      base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 3U);
  EXPECT_EQ(labels[0], u"John Doe, doe@example.com, Gogole");
  EXPECT_EQ(labels[1], u"John Doe, doe@example.com, Ggoole");
  EXPECT_EQ(labels[2], u"John Doe, john.doe@example.com, Goolge");

  // A field must have a non-empty value for each profile to be considered a
  // distinguishing field.
  profiles[1]->SetRawInfo(ADDRESS_HOME_LINE1, u"88 Nowhere Ave.");
  labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles),
      /*suggested_fields=*/std::nullopt,
      /*excluded_fields=*/{}, /*minimal_fields_shown=*/1,
      base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 3U);
  EXPECT_EQ(labels[0], u"John Doe, doe@example.com, Gogole");
  EXPECT_EQ(labels[1], u"John Doe, 88 Nowhere Ave., doe@example.com, Ggoole")
      << labels[1];
  EXPECT_EQ(labels[2], u"John Doe, john.doe@example.com");
}

// Test that labels that would otherwise have multiline values are flattened.
TEST_F(AutofillProfileTest, CreateInferredLabelsFlattensMultiLineValues) {
  std::vector<std::unique_ptr<AutofillProfile>> profiles;
  profiles.push_back(std::make_unique<AutofillProfile>(
      i18n_model_definition::kLegacyHierarchyCountryCode));
  test::SetProfileInfo(profiles[0].get(), test::SetProfileInfoOptionsBuilder()
                                              .with_first_name("John")
                                              .with_last_name("Doe")
                                              .with_email("doe@example.com")
                                              .with_address1("88 Nowhere Ave.")
                                              .with_address2("Apt. 42")
                                              .Build());

  // If the only name field in the suggested fields is the excluded field, we
  // should not fall back to the full name as a distinguishing field.
  FieldTypeSet suggested_fields = {NAME_FULL, ADDRESS_HOME_STREET_ADDRESS};
  std::vector<std::u16string> labels = AutofillProfile::CreateInferredLabels(
      ToRawPointerVector(profiles), suggested_fields, {NAME_FULL},
      /*minimal_fields_shown=*/1, base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_EQ(labels.size(), 1U);
  EXPECT_EQ(labels[0], u"88 Nowhere Ave., Apt. 42");
}

TEST_F(AutofillProfileTest, IsSubsetOf) {
  AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));
  const AutofillProfile standard_profile = test::StandardProfile();
  const AutofillProfile subset_profile = test::SubsetOfStandardProfile();

  EXPECT_FALSE(standard_profile.IsSubsetOf(comparator, subset_profile));
  EXPECT_TRUE(subset_profile.IsSubsetOf(comparator, standard_profile));

  // Profiles are subsets of themselves.
  EXPECT_TRUE(standard_profile.IsSubsetOf(comparator, standard_profile));
  EXPECT_TRUE(subset_profile.IsSubsetOf(comparator, subset_profile));
}

TEST_F(AutofillProfileTest, IsSubsetOfForFieldSet_DifferentMiddleNames) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_country("US")
                                      .Build());

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_middle_name("M")
                                      .with_last_name("Fox")
                                      .with_country("US")
                                      .Build());

  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile3, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Genevieve")
                                   .with_middle_name("Marie")
                                   .with_last_name("Fox")
                                   .with_country("US")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));

  // When a form has a NAME_FULL field rather than a NAME_MIDDLE field, consider
  // whether one profile's full name can be derived from the other's.
  EXPECT_TRUE(
      profile1.IsSubsetOfForFieldSet(comparator, profile2, {NAME_FULL}));
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile1, {NAME_FULL}));
  EXPECT_TRUE(
      profile1.IsSubsetOfForFieldSet(comparator, profile3, {NAME_FULL}));
  EXPECT_FALSE(
      profile3.IsSubsetOfForFieldSet(comparator, profile1, {NAME_FULL}));
  // True because Genevieve M Fox can be derived from Genevieve Marie Fox.
  EXPECT_TRUE(
      profile2.IsSubsetOfForFieldSet(comparator, profile3, {NAME_FULL}));
  EXPECT_FALSE(
      profile3.IsSubsetOfForFieldSet(comparator, profile2, {NAME_FULL}));

  // When a form has a NAME_MIDDLE field rather than a NAME_FULL field, consider
  // a name's constituent parts.
  EXPECT_TRUE(
      profile1.IsSubsetOfForFieldSet(comparator, profile2, {NAME_MIDDLE}));
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile1, {NAME_MIDDLE}));
  EXPECT_TRUE(
      profile1.IsSubsetOfForFieldSet(comparator, profile3, {NAME_MIDDLE}));
  EXPECT_FALSE(
      profile3.IsSubsetOfForFieldSet(comparator, profile1, {NAME_MIDDLE}));
  // False because the middle name M doesn't equal the middle name Marie.
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile3, {NAME_MIDDLE}));
  EXPECT_FALSE(
      profile3.IsSubsetOfForFieldSet(comparator, profile2, {NAME_MIDDLE}));
}

TEST_F(AutofillProfileTest, IsSubsetOfForFieldSet_DifferentFirstNames) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Cynthia")
                                      .with_last_name("Fox")
                                      .with_country("US")
                                      .Build());

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Genevieve")
                                   .with_last_name("Fox")
                                   .with_country("US")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_FALSE(
      profile1.IsSubsetOfForFieldSet(comparator, profile2, {NAME_FULL}));
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile1, {NAME_FULL}));
  EXPECT_FALSE(
      profile1.IsSubsetOfForFieldSet(comparator, profile2, {NAME_FIRST}));
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile1, {NAME_FIRST}));
}

TEST_F(AutofillProfileTest, IsSubsetOfForFieldSet_DifferentLastNames) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fuller")
                                      .with_country("US")
                                      .Build());

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Genevieve")
                                   .with_last_name("Fox")
                                   .with_country("US")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_FALSE(
      profile1.IsSubsetOfForFieldSet(comparator, profile2, {NAME_FULL}));
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile1, {NAME_FULL}));
  EXPECT_FALSE(
      profile1.IsSubsetOfForFieldSet(comparator, profile2, {NAME_LAST}));
  EXPECT_FALSE(
      profile2.IsSubsetOfForFieldSet(comparator, profile1, {NAME_LAST}));
}

TEST_F(AutofillProfileTest, IsSubsetOfForFieldSet_DifferentStreetAddresses) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile1.SetRawInfo(ADDRESS_HOME_COUNTRY, u"US");
  profile1.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS, u"274 Main St");

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile2.SetRawInfo(ADDRESS_HOME_COUNTRY, u"US");
  profile2.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS, u"275 Main Street");

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_FALSE(profile1.IsSubsetOfForFieldSet(comparator, profile2,
                                              {ADDRESS_HOME_STREET_ADDRESS}));
  EXPECT_FALSE(profile2.IsSubsetOfForFieldSet(comparator, profile1,
                                              {ADDRESS_HOME_STREET_ADDRESS}));
}

TEST_F(AutofillProfileTest, IsSubsetOfForFieldSet_DifferentNonStreetAddresses) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_address1("274 Main St")
                                      .with_city("Northhampton")
                                      .with_country("US")
                                      .Build());

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_address1("274 Main St")
                                      .with_city("Sturbridge")
                                      .with_country("US")
                                      .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_FALSE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2,
      {NAME_FULL, ADDRESS_HOME_STREET_ADDRESS, ADDRESS_HOME_CITY}));
  EXPECT_FALSE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1,
      {NAME_FULL, ADDRESS_HOME_STREET_ADDRESS, ADDRESS_HOME_CITY}));
}

TEST_F(AutofillProfileTest, SetInfo_DynamicallyCreatingAlternativeNameTree) {
  // Initially the profile's country does not support alternative names, so
  // setting it should do nothing.
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetInfoWithVerificationStatus(
      ALTERNATIVE_GIVEN_NAME, u"alt_name",
      base::i18n::GetKnownLanguageTag("en-US"), VerificationStatus::kObserved);
  ASSERT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              IsEmpty());

  // Changing the profile's country does to one that supports alternative names
  // should result in the value being stored correctly.
  profile.SetInfoWithVerificationStatus(
      ADDRESS_HOME_COUNTRY, u"JP", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kObserved);
  profile.SetInfoWithVerificationStatus(
      ALTERNATIVE_GIVEN_NAME, u"alt_name",
      base::i18n::GetKnownLanguageTag("en-US"), VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              u"alt_name");
}

TEST_F(AutofillProfileTest, SetInfo_DynamicallyDeletingAlternativeNameTree) {
  // Initially the profile's country supports alternative names, so setting it
  // should store the value as usual.
  AutofillProfile profile(AddressCountryCode("JP"));
  profile.SetInfoWithVerificationStatus(
      ALTERNATIVE_GIVEN_NAME, u"alt_name",
      base::i18n::GetKnownLanguageTag("en-US"), VerificationStatus::kObserved);
  ASSERT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              u"alt_name");

  // Changing the profile's country to one that doesn't support alternative
  // names should result in the value being wiped and not set in the future.
  profile.SetInfoWithVerificationStatus(
      ADDRESS_HOME_COUNTRY, u"XX", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              IsEmpty());
  profile.SetInfoWithVerificationStatus(
      ALTERNATIVE_GIVEN_NAME, u"alt_name",
      base::i18n::GetKnownLanguageTag("en-US"), VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              IsEmpty());
}

TEST_F(AutofillProfileTest,
       SetInfo_AlternativeNameTreeNotRecratedIfCountryDoesNotChange) {
  // Initially the profile's country supports alternative names, so setting it
  // should store the value as usual.
  AutofillProfile profile(AddressCountryCode("JP"));
  profile.SetInfoWithVerificationStatus(
      ALTERNATIVE_GIVEN_NAME, u"alt_name",
      base::i18n::GetKnownLanguageTag("en-US"), VerificationStatus::kObserved);
  ASSERT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              u"alt_name");

  // Setting the profile's country value to the existing one, shouldn't wipe the
  // data in the tree.
  profile.SetInfoWithVerificationStatus(
      ADDRESS_HOME_COUNTRY, u"Japan", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              u"alt_name");
}

TEST_F(AutofillProfileTest, SetRawInfo_DynamicallyCreatingAlternativeNameTree) {
  // Initially the profile's country does not support alternative names, so
  // setting it should do nothing.
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_GIVEN_NAME, u"alt_name",
                                           VerificationStatus::kObserved);
  ASSERT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              IsEmpty());

  // Changing the profile's country does to one that supports alternative names
  // should result in the value being stored correctly.
  profile.SetRawInfoWithVerificationStatus(ADDRESS_HOME_COUNTRY, u"JP",
                                           VerificationStatus::kObserved);
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_GIVEN_NAME, u"alt_name",
                                           VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              u"alt_name");
}

TEST_F(AutofillProfileTest, SetRawInfo_DynamicallyDeletingAlternativeNameTree) {
  // Initially the profile's country supports alternative names, so setting it
  // should store the value as usual.
  AutofillProfile profile(AddressCountryCode("JP"));
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_GIVEN_NAME, u"alt_name",
                                           VerificationStatus::kObserved);
  ASSERT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              u"alt_name");

  // Changing the profile's country to one that doesn't support alternative
  // names should result in the value being wiped and not set in the future.
  profile.SetRawInfoWithVerificationStatus(ADDRESS_HOME_COUNTRY, u"XX",
                                           VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              IsEmpty());
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_GIVEN_NAME, u"alt_name",
                                           VerificationStatus::kObserved);
  EXPECT_THAT(profile.GetInfo(ALTERNATIVE_GIVEN_NAME,
                              base::i18n::GetKnownLanguageTag("en-US")),
              IsEmpty());
}

TEST_F(AutofillProfileTest,
       IsSubsetOfForFieldSet_PostalCodesWithAndWithoutSpaces) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_zipcode("H3B 2Y5")
                                      .with_country("CA")
                                      .Build());

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Genevieve")
                                   .with_last_name("Fox")
                                   .with_zipcode("H3B2Y5")
                                   .with_country("CA")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-CA"));

  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(comparator, profile2,
                                             {NAME_FULL, ADDRESS_HOME_ZIP}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(comparator, profile1,
                                             {NAME_FULL, ADDRESS_HOME_ZIP}));
}

TEST_F(AutofillProfileTest,
       IsSubsetOfForFieldSet_PhoneNumbersWithAndWithoutSpacesAndPunctuation) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_country("CA")
                                      .with_phone("+1 (514) 444-5454")
                                      .Build());

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Genevieve")
                                   .with_last_name("Fox")
                                   .with_country("CA")
                                   .with_phone("15144445454")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-CA"));

  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
}

TEST_F(AutofillProfileTest,
       IsSubsetOfForFieldSet_PhoneNumbersWithAndWithoutCodes_US) {
  // Has country and city codes.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_country("US")
                                      .with_phone("+1 (508) 444-5454")
                                      .Build());

  // Has a city code.
  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Genevieve")
                                      .with_last_name("Fox")
                                      .with_country("US")
                                      .with_phone("5084445454")
                                      .Build());

  // Has neither a country nor a city code.
  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile3, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Genevieve")
                                   .with_last_name("Fox")
                                   .with_country("US")
                                   .with_phone("4445454")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile1.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile2.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));

  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile1.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile2.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
}

TEST_F(AutofillProfileTest,
       IsSubsetOfForFieldSet_PhoneNumbersWithAndWithoutCodes_BR) {
  // Has country and city codes.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile1, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Thiago")
                                      .with_last_name("Avila")
                                      .with_country("BR")
                                      .with_phone("5521987650000")
                                      .Build());

  // Has a city code.
  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                      .with_first_name("Thiago")
                                      .with_last_name("Avila")
                                      .with_country("BR")
                                      .with_phone("21987650000")
                                      .Build());

  // Has neither a country nor a city code.
  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile3, test::SetProfileInfoOptionsBuilder()
                                   .with_first_name("Thiago")
                                   .with_last_name("Avila")
                                   .with_country("BR")
                                   .with_phone("987650000")
                                   .Build());

  const AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("pt-BR"));

  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile1.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile2.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_WHOLE_NUMBER}));

  EXPECT_TRUE(profile1.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_TRUE(profile2.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile1.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile1, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile2.IsSubsetOfForFieldSet(
      comparator, profile3, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
  EXPECT_FALSE(profile3.IsSubsetOfForFieldSet(
      comparator, profile2, {NAME_FULL, PHONE_HOME_CITY_AND_NUMBER}));
}

TEST_F(AutofillProfileTest, IsStrictSupersetOf) {
  AutofillProfileComparator comparator(
      base::i18n::GetKnownLanguageTag("en-US"));
  const AutofillProfile standard_profile = test::StandardProfile();
  const AutofillProfile subset_profile = test::SubsetOfStandardProfile();
  const AutofillProfile different_profile =
      test::DifferentFromStandardProfile();

  EXPECT_TRUE(standard_profile.IsStrictSupersetOf(comparator, subset_profile));
  EXPECT_FALSE(subset_profile.IsStrictSupersetOf(comparator, standard_profile));
  EXPECT_FALSE(
      standard_profile.IsStrictSupersetOf(comparator, different_profile));

  // Profiles are not strict supersets of themselves.
  EXPECT_FALSE(
      standard_profile.IsStrictSupersetOf(comparator, standard_profile));
  EXPECT_FALSE(subset_profile.IsStrictSupersetOf(comparator, subset_profile));
}

TEST_F(AutofillProfileTest, TestFinalizeAfterImport) {
  // A profile with just a full name should be finalizeable.
  {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
    profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Peter Pan",
                                             VerificationStatus::kObserved);
    EXPECT_TRUE(profile.FinalizeAfterImport());
    EXPECT_EQ(profile.GetRawInfo(NAME_FIRST), u"Peter");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_FIRST),
              VerificationStatus::kParsed);
    EXPECT_EQ(profile.GetRawInfo(NAME_LAST), u"Pan");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
              VerificationStatus::kParsed);
  }
  // A profile with both a NAME_FULL and NAME_FIRST is currently not, because
  // the full name is likely to already contain the information in the first
  // name. The current completion logic does not support such a scenario because
  // it is highly likely that this scenario is caused by a classification error
  // and would not yield a correctly imported name.
  {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
    profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Peter Pan",
                                             VerificationStatus::kObserved);
    profile.SetRawInfoWithVerificationStatus(NAME_FIRST, u"Michael",
                                             VerificationStatus::kObserved);
    EXPECT_FALSE(profile.FinalizeAfterImport());
  }
}

TEST_F(AutofillProfileTest, TestFinalizeAfterImportUserVerified) {
  // This test checks the scenario where the user modified the full name in
  // the settings page. The first and last name should be parsed and
  // `FinalizeAfterImport` should return true.
  {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
    profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Peter Pan",
                                             VerificationStatus::kUserVerified);
    profile.SetRawInfoWithVerificationStatus(NAME_FIRST, u"Michael",
                                             VerificationStatus::kObserved);
    EXPECT_TRUE(profile.FinalizeAfterImport());
    EXPECT_EQ(profile.GetRawInfo(NAME_FIRST), u"Peter");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_FIRST),
              VerificationStatus::kParsed);
    EXPECT_EQ(profile.GetRawInfo(NAME_LAST), u"Pan");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
              VerificationStatus::kParsed);
    EXPECT_EQ(profile.GetRawInfo(NAME_LAST_FIRST), u"");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST_FIRST),
              VerificationStatus::kParsed);
    EXPECT_EQ(profile.GetRawInfo(NAME_LAST_SECOND), u"Pan");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST_SECOND),
              VerificationStatus::kParsed);
    EXPECT_EQ(profile.GetRawInfo(NAME_FULL), u"Peter Pan");
    EXPECT_EQ(profile.GetVerificationStatus(NAME_FULL),
              VerificationStatus::kUserVerified);
  }
}

// Tests that `FinalizeAfterImport` wipes invalid name subcomponents and
// re-parses the full name even when `NAME_FULL` is not user-verified.
TEST_F(AutofillProfileTest, TestFinalizeAfterImportWipeInvalidNameStructure) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillWipeInvalidNameStructure};

  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Peter Pan",
                                           VerificationStatus::kObserved);
  profile.SetRawInfoWithVerificationStatus(NAME_FIRST, u"Peter",
                                           VerificationStatus::kParsed);
  profile.SetRawInfoWithVerificationStatus(NAME_LAST, u"A Pan",
                                           VerificationStatus::kParsed);
  profile.SetRawInfoWithVerificationStatus(NAME_LAST_SECOND, u"A Pan",
                                           VerificationStatus::kParsed);

  EXPECT_TRUE(profile.FinalizeAfterImport());
  EXPECT_EQ(profile.GetRawInfo(NAME_FULL), u"Peter Pan");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FULL),
            VerificationStatus::kObserved);
  EXPECT_EQ(profile.GetRawInfo(NAME_FIRST), u"Peter");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FIRST),
            VerificationStatus::kParsed);
  EXPECT_EQ(profile.GetRawInfo(NAME_MIDDLE), u"");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_MIDDLE),
            VerificationStatus::kParsed);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST), u"Pan");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
            VerificationStatus::kParsed);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST_FIRST), u"");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST_FIRST),
            VerificationStatus::kParsed);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST_SECOND), u"Pan");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST_SECOND),
            VerificationStatus::kParsed);
}

// Tests that structured name subcomponents are preserved when `NAME_FULL` is
// updated via `SetRawInfoWithVerificationStatus` to a token-equivalent value,
// and wiped when updated to a non-token-equivalent value.
TEST_F(AutofillProfileTest, ResetStructuredNameTokens) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillWipeInvalidNameStructure};

  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Peter Pan",
                                           VerificationStatus::kUserVerified);
  profile.FinalizeAfterImport();

  EXPECT_EQ(profile.GetRawInfo(NAME_FIRST), u"Peter");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FIRST),
            VerificationStatus::kParsed);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST), u"Pan");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
            VerificationStatus::kParsed);

  // Lift the verification status of the last name to be `kObserved`.
  profile.SetRawInfoWithVerificationStatus(NAME_LAST, u"Pan",
                                           VerificationStatus::kObserved);
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
            VerificationStatus::kObserved);

  // Set a new full name that has the same tokens in a different order.
  profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Pan, Peter",
                                           VerificationStatus::kUserVerified);

  // After this operation, the structure should be maintained including the
  // observed status of the last name.
  EXPECT_EQ(profile.GetRawInfo(NAME_FIRST), u"Peter");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FIRST),
            VerificationStatus::kParsed);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST), u"Pan");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
            VerificationStatus::kObserved);

  // Now set a different full name.
  profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"Hook",
                                           VerificationStatus::kUserVerified);

  // Setting a non-equivalent full name should unset the child tokens.
  EXPECT_EQ(profile.GetRawInfo(NAME_FIRST), u"");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FIRST),
            VerificationStatus::kNoStatus);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST), u"");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST),
            VerificationStatus::kNoStatus);
  EXPECT_EQ(profile.GetRawInfo(NAME_LAST_SECOND), u"");
  EXPECT_EQ(profile.GetVerificationStatus(NAME_LAST_SECOND),
            VerificationStatus::kNoStatus);
}

// Tests whether calling `FinalizeAfterImport` where a root node is user
// verified to be empty, wipes the data from subcomponents.
TEST_F(AutofillProfileTest, TestFinalizeAfterImportUserVerifiedEmpty) {
  AutofillProfile profile(AddressCountryCode("JP"));
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_FULL_NAME, u"",
                                           VerificationStatus::kUserVerified);
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_FAMILY_NAME, u"Smith",
                                           VerificationStatus::kObserved);
  profile.SetRawInfoWithVerificationStatus(ALTERNATIVE_GIVEN_NAME, u"John",
                                           VerificationStatus::kObserved);
  EXPECT_TRUE(profile.FinalizeAfterImport());
  EXPECT_TRUE(profile.GetRawInfo(ALTERNATIVE_FULL_NAME).empty());
  EXPECT_EQ(profile.GetVerificationStatus(ALTERNATIVE_FULL_NAME),
            VerificationStatus::kFormatted);
  EXPECT_TRUE(profile.GetRawInfo(ALTERNATIVE_FAMILY_NAME).empty());
  EXPECT_EQ(profile.GetVerificationStatus(ALTERNATIVE_FAMILY_NAME),
            VerificationStatus::kNoStatus);
  EXPECT_TRUE(profile.GetRawInfo(ALTERNATIVE_GIVEN_NAME).empty());
  EXPECT_EQ(profile.GetVerificationStatus(ALTERNATIVE_GIVEN_NAME),
            VerificationStatus::kNoStatus);
}

TEST_F(AutofillProfileTest, SetAndGetRawInfoWithValidationStatus) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  // An unsupported type should return |kNoStatus|.
  EXPECT_EQ(profile.GetVerificationStatus(UNKNOWN_TYPE),
            VerificationStatus::kNoStatus);
  EXPECT_EQ(profile.GetVerificationStatus(PHONE_HOME_NUMBER),
            VerificationStatus::kNoStatus);

  // An unassigned supported type should return |kNoStatus|.
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FULL),
            VerificationStatus::kNoStatus);

  // Set a value with verification status and verify the results.
  profile.SetRawInfoWithVerificationStatus(NAME_FULL, u"full name",
                                           VerificationStatus::kFormatted);
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FULL),
            VerificationStatus::kFormatted);
  EXPECT_EQ(profile.GetRawInfo(NAME_FULL), u"full name");
}

TEST_F(AutofillProfileTest, SetAndGetInfoWithValidationStatus) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  // An unsupported type should return |kNoStatus|.
  EXPECT_EQ(profile.GetVerificationStatus(UNKNOWN_TYPE),
            VerificationStatus::kNoStatus);
  EXPECT_EQ(profile.GetVerificationStatus(PHONE_HOME_NUMBER),
            VerificationStatus::kNoStatus);

  // An unassigned supported type should return |kNoStatus|.
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FULL),
            VerificationStatus::kNoStatus);

  // Set a value with verification status and verify the results.
  profile.SetInfoWithVerificationStatus(
      NAME_FULL, u"full name", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kFormatted);
  EXPECT_EQ(profile.GetVerificationStatus(NAME_FULL),
            VerificationStatus::kFormatted);
  EXPECT_EQ(profile.GetRawInfo(NAME_FULL), u"full name");

  // Settings an unknown type should result in false.
  EXPECT_FALSE(profile.SetInfoWithVerificationStatus(
      UNKNOWN_TYPE, u"DM", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kFormatted));

  // Set a value with verification status and verify the results.
  EXPECT_TRUE(profile.SetInfoWithVerificationStatus(
      NAME_MIDDLE_INITIAL, u"MK", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kFormatted));
  EXPECT_EQ(profile.GetVerificationStatus(NAME_MIDDLE_INITIAL),
            VerificationStatus::kFormatted);
  EXPECT_EQ(profile.GetRawInfo(NAME_MIDDLE_INITIAL), u"MK");

  // Set a value with verification status and verify the results.
  EXPECT_TRUE(profile.SetInfoWithVerificationStatus(
      NAME_MIDDLE_INITIAL, u"CS", base::i18n::GetKnownLanguageTag("en-US"),
      VerificationStatus::kFormatted));
  EXPECT_EQ(profile.GetVerificationStatus(NAME_MIDDLE_INITIAL),
            VerificationStatus::kFormatted);
  EXPECT_EQ(profile.GetRawInfo(NAME_MIDDLE_INITIAL), u"CS");
}

TEST_F(AutofillProfileTest, MergeDataFrom_DifferentProfile) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  SetupTestProfile(a);

  // Create an identical profile except that the new profile:
  //   (1) Has a different address line 2,
  //   (2) Lacks a company name,
  //   (3) Has a different full name, and
  //   (4) Has a language code.
  AutofillProfile b = a;
  b.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  b.SetRawInfoWithVerificationStatus(ADDRESS_HOME_LINE2, u"Unit 5, area 51",
                                     VerificationStatus::kObserved);
  b.SetRawInfoWithVerificationStatus(COMPANY_NAME, std::u16string(),
                                     VerificationStatus::kObserved);

  b.SetRawInfo(NAME_MIDDLE, u"M.");
  b.SetRawInfo(NAME_FULL, u"Marion M. Morrison");
  b.set_language_code("en");
  b.FinalizeAfterImport();
  a.FinalizeAfterImport();

  EXPECT_EQ(a.MergeDataFrom(b, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithModification);
  // Merge has modified profile a, the validation is not updated.
  EXPECT_EQ(base::UTF16ToUTF8(a.GetRawInfo(ADDRESS_HOME_LINE2)),
            "Unit 5, area 51");
  EXPECT_EQ(a.GetRawInfo(COMPANY_NAME), u"Fox");
  std::u16string name =
      a.GetInfo(NAME_FULL, base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(name, u"Marion Mitchell Morrison");
  EXPECT_EQ(a.language_code(), "en");
}

TEST_F(AutofillProfileTest, MergeDataFrom_SameProfile) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  SetupTestProfile(a);

  // The profile has no full name yet. Merge will add it.
  AutofillProfile b = a;
  // For the new structured profiles, the profile must be altered for the
  // merging to have an effect. The verification status of the full name is set
  // to user verified.
  b.SetRawInfoWithVerificationStatus(NAME_FULL, b.GetRawInfo(NAME_FULL),
                                     VerificationStatus::kUserVerified);
  b.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  EXPECT_EQ(a.MergeDataFrom(b, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithModification);
  // Merge has modified profile a, the validation is not updated.
  EXPECT_EQ(1u, a.usage_history().use_count());

  // Now the profile is fully populated. Merging it again has no effect (except
  // for usage statistics).
  AutofillProfile c = a;
  c.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  c.usage_history().set_use_count(3);
  EXPECT_EQ(a.MergeDataFrom(c, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithoutModification);
  // Merge has not modified anything.
  EXPECT_EQ(3u, a.usage_history().use_count());
}

// Tests that merging two non-mergeable profiles fails and leaves the target
// profile unchanged.
TEST_F(AutofillProfileTest, MergeDataFrom_NotMergeable) {
  AutofillProfile a = test::GetFullProfile();

  AutofillProfile b = a;
  b.SetRawInfo(EMAIL_ADDRESS, u"different@example.com");
  a.FinalizeAfterImport();
  b.FinalizeAfterImport();

  const AutofillProfile expected_a = a;
  EXPECT_EQ(a.MergeDataFrom(b, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeFailed);
  EXPECT_EQ(a, expected_a);
}

// Tests that when merging two profiles, the token quality is merged.
TEST_F(AutofillProfileTest, MergeDataFrom_TokenQuality) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  AutofillProfile b((i18n_model_definition::kLegacyHierarchyCountryCode));
  // Set the same state for both profiles. Expect that a's quality will be kept.
  a.SetRawInfo(ADDRESS_HOME_STATE, u"TX");
  b.SetRawInfo(ADDRESS_HOME_STATE, u"TX");
  test_api(a.token_quality())
      .AddObservation(ADDRESS_HOME_STATE, ObservationType::kAccepted);
  test_api(b.token_quality())
      .AddObservation(ADDRESS_HOME_STATE, ObservationType::kEditedFallback);

  // Only set a city for b. Expect that its quality is carried over.
  b.SetRawInfo(ADDRESS_HOME_CITY, u"City");
  test_api(b.token_quality())
      .AddObservation(ADDRESS_HOME_CITY, ObservationType::kAccepted);

  // Finalize, merge and verify expectations.
  a.FinalizeAfterImport();
  b.FinalizeAfterImport();
  ASSERT_EQ(a.MergeDataFrom(b, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithModification);
  EXPECT_THAT(
      a.token_quality().GetObservationTypesForFieldType(ADDRESS_HOME_STATE),
      testing::UnorderedElementsAre(ObservationType::kAccepted));
  EXPECT_THAT(
      a.token_quality().GetObservationTypesForFieldType(ADDRESS_HOME_CITY),
      testing::UnorderedElementsAre(ObservationType::kAccepted));
}

TEST_F(AutofillProfileTest, OverwriteName_AddNameFull) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);

  a.SetRawInfo(NAME_FIRST, u"Marion");
  a.SetRawInfo(NAME_MIDDLE, u"Mitchell");
  a.SetRawInfo(NAME_LAST, u"Morrison");

  AutofillProfile b = a;
  a.FinalizeAfterImport();

  b.SetRawInfoWithVerificationStatus(NAME_FULL, u"Marion Mitchell Morrison",
                                     VerificationStatus::kUserVerified);
  b.FinalizeAfterImport();

  EXPECT_EQ(a.MergeDataFrom(b, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithModification);
  EXPECT_EQ(a.GetRawInfo(NAME_FIRST), u"Marion");
  EXPECT_EQ(a.GetRawInfo(NAME_MIDDLE), u"Mitchell");
  EXPECT_EQ(a.GetRawInfo(NAME_LAST), u"Morrison");
  EXPECT_EQ(a.GetRawInfo(NAME_FULL), u"Marion Mitchell Morrison");
}

// Tests that OverwriteName overwrites the name parts if they have different
// case.
TEST_F(AutofillProfileTest, OverwriteName_DifferentCase) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  AutofillProfile b = a;

  a.SetRawInfoWithVerificationStatus(NAME_FIRST, u"marion",
                                     VerificationStatus::kObserved);
  a.SetRawInfoWithVerificationStatus(NAME_MIDDLE, u"mitchell",
                                     VerificationStatus::kObserved);
  a.SetRawInfoWithVerificationStatus(NAME_LAST, u"morrison",
                                     VerificationStatus::kObserved);

  b.SetRawInfoWithVerificationStatus(NAME_FIRST, u"Marion",
                                     VerificationStatus::kObserved);
  b.SetRawInfoWithVerificationStatus(NAME_MIDDLE, u"Mitchell",
                                     VerificationStatus::kObserved);
  b.SetRawInfoWithVerificationStatus(NAME_LAST, u"Morrison",
                                     VerificationStatus::kObserved);

  a.FinalizeAfterImport();
  b.FinalizeAfterImport();

  EXPECT_EQ(a.MergeDataFrom(b, base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithModification);
  EXPECT_EQ(a.GetRawInfo(NAME_FIRST), u"Marion");
  EXPECT_EQ(a.GetRawInfo(NAME_MIDDLE), u"Mitchell");
  EXPECT_EQ(a.GetRawInfo(NAME_LAST), u"Morrison");
}

TEST_F(AutofillProfileTest, AssignmentOperator) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&a, test::SetProfileInfoOptionsBuilder()
                               .with_first_name("Marion")
                               .with_middle_name("Mitchell")
                               .with_last_name("Morrison")
                               .with_email("marion@me.xyz")
                               .with_company("Fox")
                               .with_address1("123 Zoo St.")
                               .with_address2("unit 5")
                               .with_city("Hollywood")
                               .with_state("CA")
                               .with_zipcode("91601")
                               .with_country("US")
                               .with_phone("12345678910")
                               .Build());

  // Result of assignment should be logically equal to the original profile.
  AutofillProfile b(i18n_model_definition::kLegacyHierarchyCountryCode);
  b = a;
  EXPECT_TRUE(a == b);

  // Assignment to self should not change the profile value.
  a = *&a;  // The *& defeats Clang's -Wself-assign warning.
  EXPECT_TRUE(a == b);
}

TEST_F(AutofillProfileTest, Copy) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&a, test::SetProfileInfoOptionsBuilder()
                               .with_first_name("Marion")
                               .with_middle_name("Mitchell")
                               .with_last_name("Morrison")
                               .with_email("marion@me.xyz")
                               .with_company("Fox")
                               .with_address1("123 Zoo St.")
                               .with_address2("unit 5")
                               .with_city("Hollywood")
                               .with_state("CA")
                               .with_zipcode("91601")
                               .with_country("US")
                               .with_phone("12345678910")
                               .Build());

  // Clone should be logically equal to the original.
  AutofillProfile b(a);
  EXPECT_TRUE(a == b);
}

TEST_F(AutofillProfileTest, Compare) {
  AutofillProfile a(i18n_model_definition::kLegacyHierarchyCountryCode);
  AutofillProfile b(i18n_model_definition::kLegacyHierarchyCountryCode);

  // Empty profiles are the same.
  EXPECT_EQ(a.Compare(b), 0);

  // GUIDs don't count.
  a.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  b.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  EXPECT_EQ(a.Compare(b), 0);

  // Different values produce non-zero results.
  test::SetProfileInfo(
      &a,
      test::SetProfileInfoOptionsBuilder().with_first_name("Jimmy").Build());
  test::SetProfileInfo(
      &b,
      test::SetProfileInfoOptionsBuilder().with_first_name("Ringo").Build());

  EXPECT_LT(a.Compare(b), 0);
  EXPECT_GT(b.Compare(a), 0);

  // Phone numbers are compared by the full number, including the area code.
  // This is a regression test for http://crbug.com/163024
  test::SetProfileInfo(
      &a,
      test::SetProfileInfoOptionsBuilder().with_phone("650.555.4321").Build());
  test::SetProfileInfo(
      &b,
      test::SetProfileInfoOptionsBuilder().with_phone("408.555.4321").Build());
  EXPECT_LT(a.Compare(b), 0);
  EXPECT_GT(b.Compare(a), 0);

  // Addresses are compared in full. Regression test for http://crbug.com/375545
  test::SetProfileInfo(&a, test::SetProfileInfoOptionsBuilder()
                               .with_first_name("John")
                               .Build());
  a.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS, u"line one\nline two");
  test::SetProfileInfo(&b, test::SetProfileInfoOptionsBuilder()
                               .with_first_name("John")
                               .Build());
  b.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS, u"line one\nline two\nline three");
  EXPECT_LT(a.Compare(b), 0);
  EXPECT_GT(b.Compare(a), 0);
}

// For each structured profile tokens, test the comparison operator for both the
// value and the status.
// TODO(crbug.com/40275657): Extend this test to cover i18n profiles.
TEST_F(AutofillProfileTest, Compare_StructuredTypes) {
  base::test::ScopedFeatureList feature_list(
      {features::kAutofillUseCOAddressModel,
       features::kAutofillUseINAddressModel});
  // Those types do store a verification status.
  FieldTypeSet structured_types{
      NAME_FULL,
      NAME_FIRST,
      NAME_MIDDLE,
      NAME_LAST,
      NAME_LAST_FIRST,
      NAME_LAST_SECOND,
      NAME_LAST_CONJUNCTION,
      ADDRESS_HOME_STREET_ADDRESS,
      ADDRESS_HOME_DEPENDENT_LOCALITY,
      ADDRESS_HOME_DEPENDENT_SUB_LOCALITY,
      ADDRESS_HOME_CITY,
      ADDRESS_HOME_STATE,
      ADDRESS_HOME_ZIP,
      ADDRESS_HOME_SORTING_CODE,
      ADDRESS_HOME_COUNTRY,
      ADDRESS_HOME_LANDMARK,
      ADDRESS_HOME_OVERFLOW,
      ADDRESS_HOME_OVERFLOW_AND_LANDMARK,
      ADDRESS_HOME_STREET_LOCATION_AND_LOCALITY,
      ADDRESS_HOME_BETWEEN_STREETS_OR_LANDMARK,
      ADDRESS_HOME_BETWEEN_STREETS,
      ADDRESS_HOME_BETWEEN_STREETS_1,
      ADDRESS_HOME_BETWEEN_STREETS_2,
      ADDRESS_HOME_ADMIN_LEVEL2,
      ADDRESS_HOME_HOUSE_NUMBER,
      ADDRESS_HOME_STREET_NAME,
      ADDRESS_HOME_SUBPREMISE,
      ADDRESS_HOME_STREET_LOCATION,
      ADDRESS_HOME_FLOOR,
      ADDRESS_HOME_APT,
      ADDRESS_HOME_APT_TYPE,
      ADDRESS_HOME_APT_NUM,
  };

  CountryDataMap* country_data_map = CountryDataMap::GetInstance();

  // Those values are legal for all tokens.
  const std::u16string value1 = u"DE";
  const std::u16string value2 = u"US";

  const VerificationStatus status1 = VerificationStatus::kObserved;
  const VerificationStatus status2 = VerificationStatus::kParsed;

  ASSERT_NE(value1, value2);
  ASSERT_NE(status1, status2);
  std::vector<AddressCountryCode> country_codes = base::ToVector(
      country_data_map->country_codes(), [](FixedCountryCode country_code) {
        return AddressCountryCode(std::string(country_code));
      });
  // Include the legacy country code as well.
  country_codes.push_back(i18n_model_definition::kLegacyHierarchyCountryCode);

  for (const AddressCountryCode& country_code : country_codes) {
    SCOPED_TRACE(testing::Message()
                 << "Testing the Compare method for the country: "
                 << country_code);
    for (FieldType type : structured_types) {
      if (!i18n_model_definition::IsTypeEnabledForCountry(type, country_code)) {
        continue;
      }
      // Create two empty profiles to test the tokens individually.
      AutofillProfile profile1(country_code);
      AutofillProfile profile2(country_code);

      SCOPED_TRACE(testing::Message()
                   << "Testing the Compare method for the type: "
                   << FieldTypeToStringView(type));

      SCOPED_TRACE(testing::Message()
                   << "Verify the correct result for identical values");
      profile1.SetRawInfoWithVerificationStatus(type, value1, status1);
      profile2.SetRawInfoWithVerificationStatus(type, value1, status1);
      EXPECT_EQ(profile1.Compare(profile2), 0);

      SCOPED_TRACE(testing::Message() << "Verify the sensitivity to the value");
      profile2.SetRawInfoWithVerificationStatus(type, value2, status1);
      EXPECT_NE(profile1.Compare(profile2), 0);

      SCOPED_TRACE(testing::Message()
                   << "Verify the sensitivity to the status");
      profile2.SetRawInfoWithVerificationStatus(type, value1, status2);
      EXPECT_NE(profile1.Compare(profile2), 0);
    }
  }
}

// Tests that `IsSettableType()` is true exactly for the types that
// `SetRawInfo()` stores a value for, which depend on the profile's country.
TEST_F(AutofillProfileTest, IsSettableType) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUseINAddressModel};
  const AutofillProfile profile(
      i18n_model_definition::kLegacyHierarchyCountryCode);
  EXPECT_TRUE(profile.IsSettableType(NAME_FULL));
  EXPECT_TRUE(profile.IsSettableType(EMAIL_ADDRESS));
  EXPECT_TRUE(profile.IsSettableType(EMAIL_OR_LOYALTY_MEMBERSHIP_ID));
  EXPECT_TRUE(profile.IsSettableType(PHONE_HOME_WHOLE_NUMBER));
  EXPECT_TRUE(profile.IsSettableType(ADDRESS_HOME_LINE1));
  // Setting these crashes.
  EXPECT_FALSE(profile.IsSettableType(PHONE_HOME_COUNTRY_CODE));
  EXPECT_FALSE(profile.IsSettableType(PHONE_HOME_CITY_AND_NUMBER));
  EXPECT_FALSE(profile.IsSettableType(USERNAME_AND_EMAIL_ADDRESS));
  // Setting these does nothing.
  EXPECT_FALSE(profile.IsSettableType(NAME_HONORIFIC_PREFIX));
  EXPECT_FALSE(profile.IsSettableType(CREDIT_CARD_NUMBER));
  // Address types depend on the country's address model, and synthesized
  // types are read-only.
  EXPECT_TRUE(profile.IsSettableType(ADDRESS_HOME_DEPENDENT_LOCALITY));
  EXPECT_FALSE(AutofillProfile(AddressCountryCode("US"))
                   .IsSettableType(ADDRESS_HOME_DEPENDENT_LOCALITY));
  EXPECT_TRUE(AutofillProfile(AddressCountryCode("MX"))
                  .IsSettableType(ADDRESS_HOME_LANDMARK));
  EXPECT_FALSE(AutofillProfile(AddressCountryCode("IN"))
                   .IsSettableType(ADDRESS_HOME_STREET_LOCATION_AND_LANDMARK));

  for (const char* country : {"XX", "US", "MX", "BR", "DE", "IN"}) {
    for (FieldType type : FieldTypeSet::all()) {
      SCOPED_TRACE(testing::Message() << "country=" << country << " type="
                                      << FieldTypeToStringView(type));
      AutofillProfile country_profile{AddressCountryCode(country)};
      if (country_profile.IsSettableType(type)) {
        country_profile.SetRawInfo(type,
                                   type == ADDRESS_HOME_COUNTRY ? u"DE" : u"1");
        EXPECT_TRUE(country_profile.HasRawInfo(type));
      } else if (GroupTypeOfFieldType(type) != FieldTypeGroup::kPhone &&
                 GroupTypeOfFieldType(type) != FieldTypeGroup::kEmail) {
        // The other types that don't crash are ignored.
        country_profile.SetRawInfo(type, u"1");
        EXPECT_FALSE(country_profile.HasRawInfo(type));
      }
    }
  }
}

TEST_F(AutofillProfileTest, SetRawInfoPreservesLineBreaks) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS,
                     u"123 Super St.\n"
                     u"Apt. #42");
  EXPECT_EQ(profile.GetRawInfo(ADDRESS_HOME_STREET_ADDRESS),
            u"123 Super St.\n"
            u"Apt. #42");
}

TEST_F(AutofillProfileTest, SetInfoPreservesLineBreaks) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetInfo(ADDRESS_HOME_STREET_ADDRESS,
                  u"123 Super St.\n"
                  u"Apt. #42",
                  base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(profile.GetRawInfo(ADDRESS_HOME_STREET_ADDRESS),
            u"123 Super St.\n"
            u"Apt. #42");
}

TEST_F(AutofillProfileTest, SetRawInfoDoesntTrimWhitespace) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfo(EMAIL_ADDRESS, u"\tuser@example.com    ");
  EXPECT_EQ(profile.GetRawInfo(EMAIL_ADDRESS), u"\tuser@example.com    ");
}

TEST_F(AutofillProfileTest, SetRawInfoWorksForLandmark) {
  AutofillProfile profile(AddressCountryCode("MX"));

  profile.SetRawInfo(ADDRESS_HOME_LANDMARK, u"Red tree");
  EXPECT_EQ(profile.GetRawInfo(ADDRESS_HOME_LANDMARK), u"Red tree");
}

TEST_F(AutofillProfileTest, SetRawInfoWorksForBetweenStreets) {
  AutofillProfile profile(AddressCountryCode("MX"));

  profile.SetRawInfo(ADDRESS_HOME_BETWEEN_STREETS, u"Between streets example");
  EXPECT_EQ(profile.GetRawInfo(ADDRESS_HOME_BETWEEN_STREETS),
            u"Between streets example");
}

TEST_F(AutofillProfileTest, SetInfoTrimsWhitespace) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetInfo(EMAIL_ADDRESS, u"\tuser@example.com    ",
                  base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(profile.GetRawInfo(EMAIL_ADDRESS), u"user@example.com");
}

// Test that the label is correctly set and retrieved from the profile.
TEST_F(AutofillProfileTest, SetAndGetProfileLabels) {
  AutofillProfile p(i18n_model_definition::kLegacyHierarchyCountryCode);
  EXPECT_EQ(p.profile_label(), std::string());

  p.set_profile_label("my label");
  EXPECT_EQ(p.profile_label(), "my label");
}

TEST_F(AutofillProfileTest, LabelsInAssignmentAndComparisonOperator) {
  AutofillProfile p1(i18n_model_definition::kLegacyHierarchyCountryCode);
  p1.set_profile_label("my label");

  AutofillProfile p2(i18n_model_definition::kLegacyHierarchyCountryCode);
  p2 = p1;

  // Check that the label was assigned correctly to p2.
  EXPECT_EQ(p2.profile_label(), "my label");

  // Now test that the comparison returns false if the label is not the same.
  ASSERT_EQ(p1, p2);
  p2.set_profile_label("another label");
  EXPECT_NE(p1, p2);
}

// Tests that `RecordUseAndLog()` only increments the use count if at least 60
// seconds have passed.
TEST_F(AutofillProfileTest, RecordUseAndLog_Delay) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  // AutofillProfile is initialized with a `use_count()` of 1 and a last used
  // date set to the current time.
  ASSERT_EQ(profile.usage_history().use_count(), 1u);
  // 60 seconds pass. `RecordAndLogUse()` increments the use count.
  task_environment().FastForwardBy(base::Seconds(60));
  profile.RecordAndLogUse();
  EXPECT_EQ(profile.usage_history().use_count(), 2u);
  // Not enough time passes.
  task_environment().FastForwardBy(base::Seconds(5));
  profile.RecordAndLogUse();
  EXPECT_EQ(profile.usage_history().use_count(), 2u);
  // Test that waiting times are not added up. 5 + 55 seconds don't suffice.
  task_environment().FastForwardBy(base::Seconds(55));
  profile.RecordAndLogUse();
  EXPECT_EQ(profile.usage_history().use_count(), 2u);
}

TEST_F(AutofillProfileTest, ConvertToAccountProfile) {
  const AutofillProfile kLocalProfile = test::GetFullProfile();
  ASSERT_EQ(kLocalProfile.record_type(),
            AutofillProfile::RecordType::kLocalOrSyncable);
  const AutofillProfile kAccountProfile =
      kLocalProfile.ConvertToAccountProfile();
  EXPECT_EQ(kAccountProfile.record_type(),
            AutofillProfile::RecordType::kAccount);
  EXPECT_EQ(kAccountProfile.initial_creator_id(),
            AutofillProfile::kInitialCreatorChrome);
  EXPECT_NE(kLocalProfile.guid(), kAccountProfile.guid());
  EXPECT_EQ(kLocalProfile.Compare(kAccountProfile), 0);
}

TEST_F(AutofillProfileTest, ConvertToLocalOrSyncableProfile) {
  const AutofillProfile account_name_email_profile =
      test::AccountNameEmailProfile();
  ASSERT_EQ(account_name_email_profile.record_type(),
            AutofillProfile::RecordType::kAccountNameEmail);
  const AutofillProfile local_or_syncable_profile =
      account_name_email_profile.ConvertToLocalOrSyncableProfile();
  EXPECT_EQ(local_or_syncable_profile.record_type(),
            AutofillProfile::RecordType::kLocalOrSyncable);
  EXPECT_NE(account_name_email_profile.guid(),
            local_or_syncable_profile.guid());
  EXPECT_EQ(account_name_email_profile.Compare(local_or_syncable_profile), 0);
}

TEST_F(AutofillProfileTest, RemoveInaccessibleProfileValues) {
  base::test::ScopedFeatureList feature_list(
      {features::kAutofillUseCOAddressModel,
       features::kAutofillUseINAddressModel});
  // Returns true if at least one field was removed.
  auto RemoveInaccessibleProfileValues = [](AutofillProfile& profile) {
    const FieldTypeSet inaccessible_fields =
        profile.FindInaccessibleProfileValues();
    profile.ClearFields(inaccessible_fields);
    return !inaccessible_fields.empty();
  };

  AutofillProfile actual_profile(
      i18n_model_definition::kLegacyHierarchyCountryCode);
  actual_profile.SetRawInfo(NAME_FIRST, u"Florian");

  // State is uncommon in Bolivia and inaccessible in the settings. Expect it
  // to be removed.
  actual_profile.SetRawInfo(ADDRESS_HOME_COUNTRY, u"BO");
  AutofillProfile expected_profile = actual_profile;
  actual_profile.SetRawInfo(ADDRESS_HOME_STATE, u"Dummy state");
  EXPECT_TRUE(RemoveInaccessibleProfileValues(actual_profile));
  EXPECT_EQ(actual_profile.Compare(expected_profile), 0);

  // There are no ZIP codes in Angola.
  actual_profile.SetRawInfo(ADDRESS_HOME_COUNTRY, u"AO");
  expected_profile = actual_profile;
  actual_profile.SetRawInfo(ADDRESS_HOME_ZIP, u"12345");
  EXPECT_TRUE(RemoveInaccessibleProfileValues(actual_profile));
  EXPECT_EQ(actual_profile.Compare(expected_profile), 0);

  // Dependent locality exist in India as part of the street address, which is a
  // settings visible node. These should be preserved despite not being
  // recognized by libaddressinput.
  actual_profile.SetRawInfo(ADDRESS_HOME_COUNTRY, u"IN");
  actual_profile.SetRawInfo(ADDRESS_HOME_DEPENDENT_LOCALITY, u"Locality");
  expected_profile = actual_profile;
  EXPECT_FALSE(RemoveInaccessibleProfileValues(actual_profile));
  EXPECT_EQ(actual_profile.Compare(expected_profile), 0);

  // If no country is set, the US requirements are used.
  // The US uses both ZIP codes and states.
  actual_profile.ClearFields(
      {ADDRESS_HOME_COUNTRY, ADDRESS_HOME_DEPENDENT_LOCALITY});
  actual_profile.SetRawInfo(ADDRESS_HOME_STATE, u"CA");
  actual_profile.SetRawInfo(ADDRESS_HOME_ZIP, u"12345");
  expected_profile = actual_profile;
  EXPECT_FALSE(RemoveInaccessibleProfileValues(actual_profile));
  EXPECT_EQ(actual_profile.Compare(expected_profile), 0);
}

TEST_F(AutofillProfileTest, GetStorableTypeOf) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  // Test that additional types are mapped to their stored types
  EXPECT_EQ(profile.GetStorableTypeOf(ADDRESS_HOME_LINE1),
            ADDRESS_HOME_STREET_ADDRESS);
  EXPECT_EQ(profile.GetStorableTypeOf(NAME_MIDDLE_INITIAL), NAME_MIDDLE);
  EXPECT_EQ(profile.GetStorableTypeOf(PHONE_HOME_CITY_CODE),
            PHONE_HOME_WHOLE_NUMBER);
  // Test that stored types are returned as-is.
  EXPECT_EQ(profile.GetStorableTypeOf(ADDRESS_HOME_STATE), ADDRESS_HOME_STATE);
  EXPECT_EQ(profile.GetStorableTypeOf(COMPANY_NAME), COMPANY_NAME);
}

struct GetUserVisibleTypesTestCase {
  const FieldTypeSet expected_types;
  const AddressCountryCode country_code;
};

class GetUserVisibleTypesTest
    : public AutofillProfileTest,
      public testing::WithParamInterface<GetUserVisibleTypesTestCase> {};

TEST_P(GetUserVisibleTypesTest, GetUserVisibleTypes) {
  const GetUserVisibleTypesTestCase& test = GetParam();

  AutofillProfile profile(test.country_code);
  EXPECT_EQ(profile.GetUserVisibleTypes(), test.expected_types);
}

INSTANTIATE_TEST_SUITE_P(
    AutofillProfileTest,
    GetUserVisibleTypesTest,
    testing::Values(
        GetUserVisibleTypesTestCase(
            FieldTypeSet({NAME_FULL, ADDRESS_HOME_STREET_ADDRESS,
                          ADDRESS_HOME_CITY, ADDRESS_HOME_STATE,
                          ADDRESS_HOME_ZIP, ADDRESS_HOME_COUNTRY, EMAIL_ADDRESS,
                          PHONE_HOME_WHOLE_NUMBER, COMPANY_NAME}),
            AddressCountryCode("US")),
        GetUserVisibleTypesTestCase(
            FieldTypeSet({NAME_FULL, ALTERNATIVE_FULL_NAME,
                          ADDRESS_HOME_STREET_ADDRESS, ADDRESS_HOME_STATE,
                          ADDRESS_HOME_ZIP, ADDRESS_HOME_COUNTRY, EMAIL_ADDRESS,
                          PHONE_HOME_WHOLE_NUMBER, COMPANY_NAME}),
            AddressCountryCode("JP")),
        GetUserVisibleTypesTestCase(
            FieldTypeSet({NAME_FULL, ADDRESS_HOME_STREET_ADDRESS,
                          ADDRESS_HOME_CITY, ADDRESS_HOME_STATE,
                          ADDRESS_HOME_ZIP, ADDRESS_HOME_COUNTRY, EMAIL_ADDRESS,
                          PHONE_HOME_WHOLE_NUMBER, COMPANY_NAME}),
            AddressCountryCode("GB"))),
    [](const testing::TestParamInfo<GetUserVisibleTypesTestCase>& info) {
      return info.param.country_code.value();
    });

// Tests that `AutofillProfile::RecordUseAndLog()` logs days until first usage.
TEST_F(AutofillProfileTest, EmitsDaysUntilFirstUsageProfile) {
  const size_t expect_number_of_days = 237;
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  task_environment().FastForwardBy(base::Days(expect_number_of_days));

  base::HistogramTester histogram_tester;
  profile.RecordAndLogUse();
  histogram_tester.ExpectUniqueSample("Autofill.DaysUntilFirstUsage.Profile",
                                      expect_number_of_days, 1);

  profile.RecordAndLogUse();
  EXPECT_EQ(
      histogram_tester.GetAllSamples("Autofill.DaysUntilFirstUsage.Profile")
          .size(),
      1UL);
}

TEST_F(AutofillProfileTest, GetMatchingTypes_EmptyValuePlaceholder) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillIntroduceGlobalEmptyValueRewriterRules);

  AutofillProfile profile(AddressCountryCode("US"));
  profile.SetRawInfo(ADDRESS_HOME_STATE, u"none");

  FieldTypeSet matching_types;
  profile.GetMatchingTypes(u"none", base::i18n::GetKnownLanguageTag("en-US"),
                           &matching_types);
  EXPECT_THAT(matching_types, IsEmpty());
}

// Verifies that merging profiles when one has an invalid country code does not
// cause a crash in `MergePhoneNumbers` due to `libphonenumber` failing to
// parse the number with the invalid region hint.
// This is a regression test for crbug.com/498102888.
TEST_F(AutofillProfileTest, ProfilesMerge_InvalidCountryCode) {
  // Existing profile has a US-looking number but NO country set.
  AutofillProfile existing(i18n_model_definition::kLegacyHierarchyCountryCode);
  existing.SetRawInfo(PHONE_HOME_WHOLE_NUMBER, u"6502530000");

  // Incoming profile has the same number with formatting, and invalid country
  // "XX".
  AutofillProfile incoming(AddressCountryCode("XX"));
  incoming.SetRawInfo(PHONE_HOME_WHOLE_NUMBER, u"650-253-0000");

  // They should be mergeable because:
  // 1. Phone numbers match (6502530000 vs 650-253-0000)
  // 2. Countries are mergeable because `existing` has no country.
  // This will call `MergeDataFrom(incoming, "en-US")` region hint will be "US"
  // (from app_locale).
  ASSERT_EQ(existing.MergeDataFrom(incoming,
                                   base::i18n::GetKnownLanguageTag("en-US")),
            ProfileMergeResult::kMergeSucceededWithModification);
}

#if BUILDFLAG(IS_ANDROID)

// Tests that the conversion of `AutofillProfile` between C++ and Java preserves
// a profile when converting it back and forth.
TEST_F(AutofillProfileTest, JavaObjectConversion_ExistingProfile) {
  const AutofillProfile profile =
      test::GetFullProfile(AddressCountryCode("DE"));
  const jni_zero::ScopedJavaLocalRef<JAutofillProfile> jprofile =
      profile.CreateJavaObject();
  ASSERT_TRUE(jprofile);

  // Reconstruct C++ profile using `existing_profile`.
  AutofillProfile reconstructed = AutofillProfile::CreateFromJavaObject(
      jprofile, /*existing_profile=*/&profile,
      base::i18n::GetKnownLanguageTag("en-US"));

  // Using `existing_profile` preserves the usage stats of a profile.
  EXPECT_TRUE(test_api(reconstructed).EqualsIncludingUsageStats(profile));
}

// Tests that the conversion of `AutofillProfile` between C++ and Java works
// while using `AutofillProfile::CreateFromJavaObject()` without
// `existing_profile`.
TEST_F(AutofillProfileTest, JavaObjectConversion_WithoutExistingProfile) {
  const AutofillProfile profile =
      test::GetFullProfile(AddressCountryCode("DE"));
  const jni_zero::ScopedJavaLocalRef<JAutofillProfile> jprofile =
      profile.CreateJavaObject();
  ASSERT_TRUE(jprofile);

  const AutofillProfile reconstructed = AutofillProfile::CreateFromJavaObject(
      jprofile, /*existing_profile=*/nullptr,
      base::i18n::GetKnownLanguageTag("en-US"));

  // Check fields individually since the `VerificationStatus` does not match,
  // e.g. `NAME_FIRST` is `kParsed` in `reconstructed` since it was deduced from
  // `NAME_FULL`, while it is `kObserved` in `profile`.
  EXPECT_EQ(reconstructed.guid(), profile.guid());
  EXPECT_EQ(reconstructed.GetRawInfo(NAME_FULL), profile.GetRawInfo(NAME_FULL));
  EXPECT_EQ(reconstructed.GetRawInfo(ADDRESS_HOME_STREET_ADDRESS),
            profile.GetRawInfo(ADDRESS_HOME_STREET_ADDRESS));
  EXPECT_EQ(reconstructed.GetRawInfo(ADDRESS_HOME_CITY),
            profile.GetRawInfo(ADDRESS_HOME_CITY));
  EXPECT_EQ(reconstructed.GetRawInfo(ADDRESS_HOME_STATE),
            profile.GetRawInfo(ADDRESS_HOME_STATE));
  EXPECT_EQ(reconstructed.GetRawInfo(ADDRESS_HOME_ZIP),
            profile.GetRawInfo(ADDRESS_HOME_ZIP));
  EXPECT_EQ(reconstructed.GetRawInfo(ADDRESS_HOME_COUNTRY), u"DE");
  EXPECT_EQ(reconstructed.GetRawInfo(PHONE_HOME_WHOLE_NUMBER),
            profile.GetRawInfo(PHONE_HOME_WHOLE_NUMBER));
  EXPECT_EQ(reconstructed.GetRawInfo(EMAIL_ADDRESS),
            profile.GetRawInfo(EMAIL_ADDRESS));
}

// Tests that `AutofillProfile.getInfo()` returns `GetRawInfo()` in Java.
TEST_F(AutofillProfileTest, JavaObjectConversion_getInfo) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  const AutofillProfile profile =
      test::GetFullProfile(AddressCountryCode("DE"));
  const jni_zero::ScopedJavaLocalRef<jobject> jprofile =
      profile.CreateJavaObject();
  ASSERT_TRUE(jprofile);

  // In Java, `getInfo(NAME_FULL)` returns `GetRawInfo(NAME_FULL)`.
  EXPECT_EQ(Java_AutofillProfile_getInfo(env, jprofile, NAME_FULL),
            profile.GetRawInfo(NAME_FULL));
  // In Java, `getInfo(ADDRESS_HOME_COUNTRY)` returns
  // `GetRawInfo(ADDRESS_HOME_COUNTRY)` (e.g. "DE"), not the localized country
  // name.
  EXPECT_EQ(Java_AutofillProfile_getInfo(env, jprofile, ADDRESS_HOME_COUNTRY),
            u"DE");
}

TEST_F(AutofillProfileTest,
       JavaObjectConversion_PropagateModificationsFromJava) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  const AutofillProfile profile =
      test::GetFullProfile(AddressCountryCode("DE"));
  const jni_zero::ScopedJavaLocalRef<JAutofillProfile> jprofile =
      profile.CreateJavaObject();
  ASSERT_TRUE(jprofile);

  // Modify some fields in Java.
  Java_AutofillProfile_setInfo(
      env, jprofile, static_cast<int32_t>(ADDRESS_HOME_COUNTRY), u"US",
      std::to_underlying(VerificationStatus::kUserVerified));
  Java_AutofillProfile_setInfo(
      env, jprofile, static_cast<int32_t>(NAME_FULL), u"Something Else",
      std::to_underlying(VerificationStatus::kUserVerified));
  Java_AutofillProfile_setInfo(
      env, jprofile, static_cast<int32_t>(EMAIL_ADDRESS),
      profile.GetRawInfo(EMAIL_ADDRESS),
      std::to_underlying(VerificationStatus::kNoStatus));

  AutofillProfile modified_profile = AutofillProfile::CreateFromJavaObject(
      jprofile, &profile, base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_EQ(modified_profile.GetRawInfo(ADDRESS_HOME_COUNTRY), u"US");
  EXPECT_EQ(modified_profile.GetVerificationStatus(ADDRESS_HOME_COUNTRY),
            VerificationStatus::kUserVerified);

  EXPECT_EQ(modified_profile.GetInfo(NAME_FULL,
                                     base::i18n::GetKnownLanguageTag("en-US")),
            u"Something Else");
  EXPECT_EQ(modified_profile.GetRawInfo(NAME_FIRST), u"Something");
  EXPECT_EQ(modified_profile.GetRawInfo(NAME_LAST), u"Else");

  EXPECT_EQ(modified_profile.GetVerificationStatus(EMAIL_ADDRESS),
            VerificationStatus::kNoStatus);
}

#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

}  // namespace autofill
