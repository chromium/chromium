// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/suggestions/addresses/address_suggestion_generator.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/addresses/test_address_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_i18n_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_test_api.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/geo/phone_number_i18n.h"
#include "components/autofill/core/browser/strike_databases/addresses/address_on_typing_suggestion_strike_database.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_test_helpers.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/signatures.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {
namespace {

using ::autofill::test::MakeGuid;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::Optional;
using ::testing::Property;
using ::testing::ResultOf;
using ::testing::SizeIs;

auto HasRawInfo(FieldType type, const std::u16string& expected) {
  return ResultOf(
      [type](const AutofillProfile& p) { return p.GetRawInfo(type); },
      expected);
}

constexpr char kAddressesSuppressedHistogramName[] =
    "Autofill.AddressesSuppressedForDisuse";

Matcher<Suggestion> EqualsManageAddressesSuggestion() {
  return EqualsSuggestion(
      SuggestionType::kManageAddress,
      l10n_util::GetStringUTF16(IDS_AUTOFILL_MANAGE_ADDRESSES),
      Suggestion::Icon::kSettings);
}

// Checks that `arg` contains necessary address footer suggestions. `arg`
// has to be of type std::vector<Suggestion>.
MATCHER(ContainsAddressFooterSuggestions, "") {
  EXPECT_GT(arg.size(), 2ul);
  EXPECT_THAT(arg[arg.size() - 2],
              EqualsSuggestion(SuggestionType::kSeparator));
  EXPECT_THAT(arg.back(), EqualsManageAddressesSuggestion());
  return true;
}

#if BUILDFLAG(IS_ANDROID)
// Scopes an inactive Finch `base::FieldTrial` controlling
// `kAutofillOnTypingIgnoresAutocompleteOff` so tests can verify when
// `base::FeatureList::IsEnabled()` activates the trial.
class ScopedAutocompleteOffFieldTrial {
 public:
  static constexpr char kTrialName[] = "AutofillOnTypingIgnoresAutocompleteOff";

  explicit ScopedAutocompleteOffFieldTrial(bool enable_feature) {
    // `Init()` backs up the global `FieldTrialList` (which
    // `InitWithFeatureList()` alone does not) so the trial does not leak across
    // test cases.
    isolated_trial_scope_.Init();
    base::FieldTrial* trial = base::FieldTrialList::CreateFieldTrial(
        kTrialName, enable_feature ? "Enabled" : "Control");
    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(
        features::kAutofillAddressSuggestionsOnTyping.name,
        /*disable_features=*/"");
    feature_list->RegisterFieldTrialOverride(
        features::kAutofillOnTypingIgnoresAutocompleteOff.name,
        enable_feature ? base::FeatureList::OVERRIDE_ENABLE_FEATURE
                       : base::FeatureList::OVERRIDE_DISABLE_FEATURE,
        trial);
    scoped_feature_list_.InitWithFeatureList(std::move(feature_list));
  }

  bool IsActive() const {
    return base::FieldTrialList::IsTrialActive(kTrialName);
  }

 private:
  base::test::ScopedFeatureList isolated_trial_scope_;
  base::test::ScopedFeatureList scoped_feature_list_;
};
#endif  // BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/40100455): Add tests for generating icons for suggestions.
class AddressSuggestionGeneratorTest : public testing::Test {
 public:
  void SetUp() override {
    address_data().SetPrefService(autofill_client_.GetPrefs());
    address_data().SetSyncServiceForTest(&sync_service_);
  }

  TestAddressDataManager& address_data() {
    return autofill_client_.GetPersonalDataManager()
        .test_address_data_manager();
  }

  TestAutofillClient* autofill_client() { return &autofill_client_; }

  std::vector<Suggestion> GetSuggestionsForProfiles(
      const FormFieldData& field_data,
      FieldType field_type) {
    FormData form_data;
    test_api(form_data).Append(field_data);
    return GetSuggestionsForProfiles(form_data, field_data.global_id(),
                                     {field_type});
  }

  std::vector<Suggestion> GetSuggestionsForProfiles(
      const FormData& form_data,
      FieldGlobalId trigger_field_id,
      const std::vector<FieldType>& field_types) {
    FormStructure form_structure(form_data);
    return GetSuggestionsForProfiles(form_structure, trigger_field_id,
                                     field_types);
  }

  std::vector<Suggestion> GetSuggestionsForProfiles(
      FormStructure& form_structure,
      FieldGlobalId trigger_field_id,
      const std::vector<FieldType>& field_types) {
    test_api(form_structure).SetFieldTypes(field_types);
    std::vector<Suggestion> suggestions;
    AddressSuggestionGenerator address_suggestion_generator(
        mojom::AutofillSuggestionTriggerSource::kFormControlElementClicked);
    auto on_suggestions_generated =
        [&suggestions](
            SuggestionGenerator::ReturnedSuggestions returned_suggestions) {
          suggestions = std::move(returned_suggestions.second);
        };
    const AutofillField* trigger_field =
        form_structure.GetFieldById(trigger_field_id);
    address_suggestion_generator.GenerateSuggestions(
        form_structure.ToFormData(), *trigger_field, &form_structure,
        trigger_field, autofill_client_, on_suggestions_generated);
    return suggestions;
  }

  std::vector<Suggestion> GetSuggestionsOnTypingWithPrefix(
      const std::u16string& prefix) {
    FormFieldData field;
    field.set_value(prefix);
    FormData form;
    test_api(form).Append(field);

    return GetSuggestionsOnTypingForProfile(autofill_client_, form, field);
  }

  AutofillProfile AddProfileWithValues(
      const std::vector<std::pair<FieldType, std::u16string>>& values,
      size_t use_count) {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
    for (const std::pair<FieldType, std::u16string>& field_and_value : values) {
      profile.SetRawInfo(field_and_value.first, field_and_value.second);
    }
    profile.usage_history().set_use_count(use_count);
    address_data().AddProfile(profile);
    return profile;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAutofillAddressSuggestionsOnTyping};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::SYSTEM_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  TestAutofillClient autofill_client_;
  syncer::TestSyncService sync_service_;
};

#if !BUILDFLAG(IS_IOS)
// Tests that `SuggestionType::AddressEntryOnTyping` suggestions are returned
// when the triggering field contents matches profile data.
TEST_F(AddressSuggestionGeneratorTest,
       GetSuggestionsOnTypingForProfile_ReturnMatchingSuggestions) {
  AutofillProfile profile_1(i18n_model_definition::kLegacyHierarchyCountryCode);
  AutofillProfile profile_2(i18n_model_definition::kLegacyHierarchyCountryCode);
  AutofillProfile profile_3(i18n_model_definition::kLegacyHierarchyCountryCode);

  profile_1.SetRawInfo(NAME_FULL, u"Jef dean");
  profile_2.SetRawInfo(NAME_FULL, u"Larry page");
  profile_2.SetRawInfo(ADDRESS_HOME_LINE1, u"4398 Wallaby Way");
  profile_3.SetRawInfo(NAME_FULL, u"Sundar pichai");

  address_data().AddProfile(profile_1);
  address_data().AddProfile(profile_2);
  address_data().AddProfile(profile_3);

  ASSERT_EQ(address_data().GetProfilesToSuggest().size(), 3u);

  // Expects that no suggestion is returned if the field content matches
  // `NAME_FULL` prefix from the top profile but the field content
  // has only 1 character.
  EXPECT_EQ(GetSuggestionsOnTypingWithPrefix(u"W").size(), 0u);
  // Expects that no suggestion is returned if the field content matches
  // `NAME_FULL` prefix from the top profile but the field content
  // has only 2 characters.
  EXPECT_EQ(GetSuggestionsOnTypingWithPrefix(u"Su").size(), 0u);
  // Expects that suggestions are returned if the field content matches
  // prefix data from the top profile, even when the field content
  // has more than 3 characters. Note that a suggestion for `FIRST_NAME` is not
  // returned because the string value it would fill in the field and the typed
  // data is not large enough.
  EXPECT_THAT(
      GetSuggestionsOnTypingWithPrefix(u"Sund"),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                   u"Sundar pichai"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageAddress)));
  // Expects that suggestions are returned if the field content matches
  // prefix data from the second profile when the field content
  // has more than 3 characters.
  EXPECT_THAT(
      GetSuggestionsOnTypingWithPrefix(u"Larr"),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                   u"Larry page"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageAddress)));
  // Expects NO suggestions are returned if the field content matches
  // prefix data from the third profile, even when the field content
  // has more than 3 characters.
  EXPECT_EQ(GetSuggestionsOnTypingWithPrefix(u"Jef").size(), 0u);
  // Test that suggestions are created for different field types as well.
  EXPECT_THAT(
      GetSuggestionsOnTypingWithPrefix(u"439"),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                   u"4398 Wallaby Way"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests that `SuggestionType::kAddressEntryOnTyping` suggestions are suppressed
// when `should_autocomplete` is false (`autocomplete="off"`), except on mobile
// when `kAutofillOnTypingIgnoresAutocompleteOff` is enabled.
TEST_F(AddressSuggestionGeneratorTest,
       GetSuggestionsOnTypingForProfile_AutocompleteOff) {
  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);

  FormFieldData field;
  field.set_value(u"Sund");
  field.set_should_autocomplete(false);
  FormData form;
  test_api(form).Append(field);

#if BUILDFLAG(IS_ANDROID)
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kAutofillOnTypingIgnoresAutocompleteOff);
    EXPECT_THAT(
        GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
        IsEmpty());
  }

  {
    base::test::ScopedFeatureList scoped_feature_list{
        features::kAutofillOnTypingIgnoresAutocompleteOff};
    EXPECT_THAT(
        GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
        ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                     u"Sundar pichai"),
                    EqualsSuggestion(SuggestionType::kSeparator),
                    EqualsSuggestion(SuggestionType::kManageAddress)));
  }
#else
  EXPECT_THAT(GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
              IsEmpty());
#endif  // BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_ANDROID)
// Tests that `kAutofillOnTypingIgnoresAutocompleteOff` activates symmetrically
// across both `should_autocomplete() == true` and `false` fields (and both
// Control and Enabled arms) when the typed text matches stored profile data.
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_IgnoresAutocompleteOff_ActivatesTrialSymmetrically) {
  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);

  for (const bool enable_feature : {false, true}) {
    for (const bool should_autocomplete : {false, true}) {
      ScopedAutocompleteOffFieldTrial trial(enable_feature);
      ASSERT_FALSE(trial.IsActive());

      FormFieldData field;
      field.set_value(u"Sund");
      field.set_should_autocomplete(should_autocomplete);
      FormData form;
      test_api(form).Append(field);

      const std::vector<Suggestion> suggestions =
          GetSuggestionsOnTypingForProfile(*autofill_client(), form, field);
      EXPECT_TRUE(trial.IsActive());
      if (should_autocomplete || enable_feature) {
        EXPECT_THAT(
            suggestions,
            ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                         u"Sundar pichai"),
                        EqualsSuggestion(SuggestionType::kSeparator),
                        EqualsSuggestion(SuggestionType::kManageAddress)));
      } else {
        EXPECT_THAT(suggestions, IsEmpty());
      }
    }
  }
}

// Tests that `kAutofillOnTypingIgnoresAutocompleteOff` does not activate when
// there are no stored profiles or when the typed input does not match any
// stored profile data (avoiding study dilution).
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_IgnoresAutocompleteOff_DoesNotActivateOnNonMatchingInput) {
  // No stored profiles.
  for (const bool should_autocomplete : {false, true}) {
    ScopedAutocompleteOffFieldTrial trial(/*enable_feature=*/true);
    ASSERT_FALSE(trial.IsActive());

    FormFieldData field;
    field.set_value(u"Sund");
    field.set_should_autocomplete(should_autocomplete);
    FormData form;
    test_api(form).Append(field);

    EXPECT_THAT(
        GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
        IsEmpty());
    EXPECT_FALSE(trial.IsActive());
  }

  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);

  // Empty focus, `< 3` characters, non-matching text, and matching prefix with
  // fewer than `min_missing_characters_number` remaining characters.
  for (const std::u16string& value : {u"", u"Su", u"weather", u"Sundar pic"}) {
    for (const bool should_autocomplete : {false, true}) {
      ScopedAutocompleteOffFieldTrial trial(/*enable_feature=*/true);
      ASSERT_FALSE(trial.IsActive());

      FormFieldData field;
      field.set_value(value);
      field.set_should_autocomplete(should_autocomplete);
      FormData form;
      test_api(form).Append(field);

      EXPECT_THAT(
          GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
          IsEmpty());
      EXPECT_FALSE(trial.IsActive());
    }
  }
}

// Tests that `kAutofillOnTypingIgnoresAutocompleteOff` still activates even
// when the matched `FieldType` is blocked by
// `AddressOnTypingSuggestionStrikeDatabase`, preventing cross-session SRM.
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_IgnoresAutocompleteOff_ActivatesTrialBeforeStrikeSuppression) {
  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);

  AddressOnTypingSuggestionStrikeDatabase* strike_database =
      address_data().GetAddressOnTypingSuggestionStrikeDatabase();
  ASSERT_NE(strike_database, nullptr);
  strike_database->AddStrikes(strike_database->GetMaxStrikesLimit(),
                              base::NumberToString(NAME_FULL));

  for (const bool enable_feature : {false, true}) {
    for (const bool should_autocomplete : {false, true}) {
      ScopedAutocompleteOffFieldTrial trial(enable_feature);
      ASSERT_FALSE(trial.IsActive());

      FormFieldData field;
      field.set_value(u"Sund");
      field.set_should_autocomplete(should_autocomplete);
      FormData form;
      test_api(form).Append(field);

      EXPECT_THAT(
          GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
          IsEmpty());
      EXPECT_TRUE(trial.IsActive());
    }
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

// Tests that `SuggestionType::kAddressEntryOnTyping` suggestions are not
// offered on `<input type="password">` fields.
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_PasswordInputElement_NoSuggestionsReturned) {
  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);

  FormFieldData field;
  field.set_value(u"Sund");
  field.set_form_control_type(FormControlType::kInputPassword);
  FormData form;
  test_api(form).Append(field);

  EXPECT_THAT(GetSuggestionsOnTypingForProfile(*autofill_client(), form, field),
              IsEmpty());
}

// Tests that `SuggestionType::kAddressEntryOnTyping` suggestions are suppressed
// on fields with an unrecognized `autocomplete` attribute on desktop, but
// remain offered on mobile (Android).
TEST_F(AddressSuggestionGeneratorTest,
       GetSuggestionsOnTypingForProfile_AutocompleteUnrecognized) {
  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);

  FormData form = test::GetFormData(
      {.fields = {
           {.value = u"Sund", .autocomplete_attribute = "unrecognized"}}});

#if BUILDFLAG(IS_ANDROID)
  for (const bool ignore_autocomplete_off : {false, true}) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(
        features::kAutofillOnTypingIgnoresAutocompleteOff,
        ignore_autocomplete_off);
    EXPECT_THAT(
        GetSuggestionsForProfiles(form, form.fields()[0].global_id(),
                                  {UNKNOWN_TYPE}),
        ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                     u"Sundar pichai"),
                    EqualsSuggestion(SuggestionType::kSeparator),
                    EqualsSuggestion(SuggestionType::kManageAddress)));
  }
#else
  EXPECT_THAT(GetSuggestionsForProfiles(form, form.fields()[0].global_id(),
                                        {UNKNOWN_TYPE}),
              IsEmpty());
#endif  // BUILDFLAG(IS_ANDROID)
}

// Tests that when `kAutofillAddressSuggestionsOnTypingLimitPerFieldType` is
// enabled, profiles missing a value for a given `FieldType` do not consume one
// of the 3 per-type candidate slots.
TEST_F(AddressSuggestionGeneratorTest,
       GetSuggestionsOnTypingForProfile_LimitPerFieldType_SkipsEmptyValues) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAddressSuggestionsOnTypingLimitPerFieldType};

  // Ranked 1st -> 4th by decreasing `use_count`: the top profile lacks
  // `ADDRESS_HOME_LINE1`, while all 4 profiles have `NAME_FULL`.
  AddProfileWithValues({{NAME_FULL, u"Sundar Pichai"}}, /*use_count=*/8);
  AddProfileWithValues(
      {{NAME_FULL, u"Larry Page"}, {ADDRESS_HOME_LINE1, u"4398 Wallaby Way"}},
      /*use_count=*/6);
  AddProfileWithValues({{NAME_FULL, u"Sergey Brin"},
                        {ADDRESS_HOME_LINE1, u"742 Evergreen Terrace"}},
                       /*use_count=*/4);
  AddProfileWithValues({{NAME_FULL, u"Jeffrey Dean"},
                        {ADDRESS_HOME_LINE1, u"1600 Amphitheatre Pkwy"}},
                       /*use_count=*/2);

  // The top profile's empty `ADDRESS_HOME_LINE1` does not consume a slot, so
  // the 4th profile is reached as the 3rd `ADDRESS_HOME_LINE1` value.
  EXPECT_THAT(
      GetSuggestionsOnTypingWithPrefix(u"160"),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                   u"1600 Amphitheatre Pkwy"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageAddress)));

  // The first 3 profiles already fill the 3-value cap for `NAME_FULL`, so the
  // 4th profile's `NAME_FULL` is excluded.
  EXPECT_THAT(GetSuggestionsOnTypingWithPrefix(u"Jef"), IsEmpty());
}

// Tests that when `kAutofillAddressSuggestionsOnTypingLimitPerFieldType` is
// enabled, duplicate values across ranked profiles do not consume extra
// per-type candidate slots or emit duplicate suggestions.
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_LimitPerFieldType_SkipsDuplicateValues) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAddressSuggestionsOnTypingLimitPerFieldType};

  const AutofillProfile top_profile = AddProfileWithValues(
      {{EMAIL_ADDRESS, u"primary@gmail.com"}}, /*use_count=*/8);
  AddProfileWithValues({{EMAIL_ADDRESS, u"primary@gmail.com"}},
                       /*use_count=*/6);
  AddProfileWithValues({{EMAIL_ADDRESS, u"work@company.com"}}, /*use_count=*/4);
  AddProfileWithValues({{EMAIL_ADDRESS, u"secondary@gmail.com"}},
                       /*use_count=*/2);

  // The duplicate `primary@gmail.com` does not consume a 2nd slot, so the 4th
  // profile is reached as the 3rd distinct `EMAIL_ADDRESS`.
  EXPECT_THAT(
      GetSuggestionsOnTypingWithPrefix(u"sec"),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                   u"secondary@gmail.com"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageAddress)));

  // Typing a prefix matching the duplicated email yields a single suggestion
  // attributed to `top_profile`.
  EXPECT_THAT(GetSuggestionsOnTypingWithPrefix(u"pri"),
              ElementsAre(EqualsSuggestion(
                              SuggestionType::kAddressEntryOnTyping,
                              u"primary@gmail.com", Suggestion::Icon::kNoIcon,
                              Suggestion::AutofillProfilePayload(
                                  Suggestion::Guid(top_profile.guid()))),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests Autofill on typing feature flag feature params (not all but the more
// sensitive ones).
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_OverrideParams_ReturnMatchingSuggestions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/{{features::kAutofillAddressSuggestionsOnTyping,
                             {{"min_number_characters_to_match", "4"},
                              {"field_types", "7-10"}}}},
      /*disabled_features=*/{});
  AutofillProfile profile_1(i18n_model_definition::kLegacyHierarchyCountryCode);

  profile_1.SetRawInfo(NAME_FULL, u"Sundar pichai");
  profile_1.SetRawInfo(ADDRESS_HOME_ZIP, u"4398125123");

  address_data().AddProfile(profile_1);

  ASSERT_EQ(address_data().GetProfilesToSuggest().size(), 1u);

  // Expects that no suggestion is returned if the field content matches
  // `NAME_FULL` prefix but the field content has less than 4 characters.
  EXPECT_EQ(GetSuggestionsOnTypingWithPrefix(u"S").size(), 0u);
  EXPECT_EQ(GetSuggestionsOnTypingWithPrefix(u"Su").size(), 0u);
  EXPECT_EQ(GetSuggestionsOnTypingWithPrefix(u"Sun").size(), 0u);

  // Expects that a suggestion is returned if the field content has 4 characters
  // and matches the `NAME_FULL` prefix.
  EXPECT_THAT(
      GetSuggestionsOnTypingWithPrefix(u"Sund"),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                   u"Sundar pichai"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageAddress)));
  // The available field types to build Autofill on type suggestions (from the
  // feature param) was overridden and does not contain ZIP_CODE.
  EXPECT_TRUE(GetSuggestionsOnTypingWithPrefix(u"4398").empty());
}

// Tests that overring the possible Autofill on typing types via feature params
// with a string that cannot be parsed, leads to no suggestion being shown (and
// no crash).
TEST_F(
    AddressSuggestionGeneratorTest,
    GetSuggestionsOnTypingForProfile_OverrideParams_UnparseableFieldTypesParam_DoNotReturnSuggestions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/{{features::kAutofillAddressSuggestionsOnTyping,
                             {{"field_types", "7/"}}}},
      /*disabled_features=*/{});
  AutofillProfile profile_1(i18n_model_definition::kLegacyHierarchyCountryCode);

  profile_1.SetRawInfo(NAME_FULL, u"Sundar pichai");

  address_data().AddProfile(profile_1);

  ASSERT_EQ(address_data().GetProfilesToSuggest().size(), 1u);

  // Expects that a suggestion is returned if the field content has 4 characters
  // and matches the `NAME_FULL` prefix.
  EXPECT_TRUE(GetSuggestionsOnTypingWithPrefix(u"Sun").empty());
}

// Tests that Autofill on typing suggestions are not shown on classified fields
// if `allow_only_on_unclassified_fields` is set to true.
TEST_F(AddressSuggestionGeneratorTest,
       GetSuggestionsOnTypingForProfile_AllowOnlyOnUnclassifiedFields) {
  // 1. Set up profiles.
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfo(ADDRESS_HOME_LINE1, u"4398 Wallaby Way");
  address_data().AddProfile(profile);
  ASSERT_EQ(address_data().GetProfilesToSuggest().size(), 1u);

  // 2. Create a triggering field.
  FormFieldData email_field;
  email_field.set_value(u"439");  // Matches address line 1, but not email.

  // Test Case A: allow_only_on_unclassified_fields = false
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kAutofillAddressSuggestionsOnTyping,
                               {{"allow_only_on_unclassified_fields",
                                 "false"}}}},
        /*disabled_features=*/{});

    // Trigger suggestions. Since regular suggestions fail (no matching email),
    // it falls back to "on typing" and should return the address line 1
    // suggestion since it is allowed on classified fields as well.
    std::vector<Suggestion> suggestions =
        GetSuggestionsForProfiles(email_field, EMAIL_ADDRESS);

    EXPECT_THAT(
        suggestions,
        ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                     u"4398 Wallaby Way"),
                    EqualsSuggestion(SuggestionType::kSeparator),
                    EqualsSuggestion(SuggestionType::kManageAddress)));
  }

  // Test Case B: allow_only_on_unclassified_fields = true
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kAutofillAddressSuggestionsOnTyping,
                               {{"allow_only_on_unclassified_fields",
                                 "true"}}}},
        /*disabled_features=*/{});

    // Trigger suggestions. Since the field is classified (EMAIL_ADDRESS) and
    // the param is true, it should NOT fall back to "on typing" suggestions.
    std::vector<Suggestion> suggestions =
        GetSuggestionsForProfiles(email_field, EMAIL_ADDRESS);

    EXPECT_TRUE(suggestions.empty());
  }
}
#else
// Tests that `SuggestionType::kAddressEntryOnTyping` suggestions are not
// returned on iOS.
TEST_F(AddressSuggestionGeneratorTest,
       GetSuggestionsOnTypingForProfile_NotReturnedOnIos) {
  AddProfileWithValues({{NAME_FULL, u"Sundar pichai"}}, /*use_count=*/1);
  EXPECT_THAT(GetSuggestionsOnTypingWithPrefix(u"Sund"), IsEmpty());
}
#endif  // !BUILDFLAG(IS_IOS)

// Tests that special characters will be used while prefix matching the user's
// field input with the available emails to suggest.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_UseSpecialCharactersInEmail) {
  AutofillProfile profile_1(i18n_model_definition::kLegacyHierarchyCountryCode);
  AutofillProfile profile_2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile_1.SetRawInfo(EMAIL_ADDRESS, u"test@email.xyz");
  profile_2.SetRawInfo(EMAIL_ADDRESS, u"test1@email.xyz");
  address_data().AddProfile(profile_1);
  address_data().AddProfile(profile_2);
  ASSERT_EQ(address_data().GetProfilesToSuggest().size(), 2u);

  std::vector<AutofillProfile> profiles = GetProfilesToSuggestForTest(
      address_data(), test::GetFormFieldData({.value = u"Test@"}),
      EMAIL_ADDRESS, {});

  EXPECT_THAT(profiles, ElementsAre(profile_1));
}

TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_HideSubsets) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile, test::SetProfileInfoOptionsBuilder()
                    .with_first_name("Marion")
                    .with_middle_name("Mitchell")
                    .with_last_name("Morrison")
                    .with_email("johnwayne@me.xyz")
                    .with_company("Fox")
                    .with_address1("123 Zoo St.\nSecond Line\nThird line")
                    .with_address2("unit 5")
                    .with_city("Hollywood")
                    .with_state("CA")
                    .with_zipcode("91601")
                    .with_country("US")
                    .with_phone("12345678910")
                    .Build());

  // Dupe profile, except different in email address (irrelevant for this form).
  AutofillProfile profile1 = profile;
  profile1.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  profile1.SetRawInfo(EMAIL_ADDRESS, u"spam_me@example.com");

  // Dupe profile, except different in address state.
  AutofillProfile profile2 = profile;
  profile2.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  profile2.SetRawInfo(ADDRESS_HOME_STATE, u"TX");

  // Subset profile.
  AutofillProfile profile3 = profile;
  profile3.set_guid(base::Uuid::GenerateRandomV4().AsLowercaseString());
  profile3.SetRawInfo(ADDRESS_HOME_STATE, std::u16string());

  // For easier results verification, make sure |profile| is suggested first.
  profile.usage_history().set_use_count(5);
  address_data().AddProfile(profile);
  address_data().AddProfile(profile1);
  address_data().AddProfile(profile2);
  address_data().AddProfile(profile3);

  // Simulate a form with street address, city and state.
  FieldTypeSet types = {ADDRESS_HOME_CITY, ADDRESS_HOME_STATE};
  std::vector<AutofillProfile> profiles = GetProfilesToSuggestForTest(
      address_data(), test::GetFormFieldData({.value = u"123"}),
      ADDRESS_HOME_STREET_ADDRESS, types);
  EXPECT_THAT(profiles, ElementsAre(HasRawInfo(ADDRESS_HOME_STATE, u"CA"),
                                    HasRawInfo(ADDRESS_HOME_STATE, u"TX")));
}

// Drawing takes noticeable time when there are more than 10 profiles.
// Therefore, we keep only the 10 first suggested profiles.
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_SuggestionsLimit) {
  std::vector<AutofillProfile> profiles;
  for (size_t i = 0; i < 2 * kMaxDeduplicatedProfilesForSuggestion; ++i) {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
    test::SetProfileInfo(
        &profile, test::SetProfileInfoOptionsBuilder()
                      .with_first_name(base::StringPrintf("Marion%zu", i))
                      .with_middle_name("Mitchell")
                      .with_last_name("Morrison")
                      .with_email("johnwayne@me.xyz")
                      .with_company("Fox")
                      .with_address1("123 Zoo St.\nSecond Line\nThird line")
                      .with_address2("unit 5")
                      .with_city("Hollywood")
                      .with_state("CA")
                      .with_zipcode("91601")
                      .with_country("US")
                      .with_phone("12345678910")
                      .Build());
    address_data().AddProfile(profile);
    profiles.push_back(profile);
  }

  std::vector<AutofillProfile> suggested_profiles = GetProfilesToSuggestForTest(
      address_data(), test::GetFormFieldData({.value = u"Ma"}), NAME_FIRST, {});

  ASSERT_EQ(2 * kMaxDeduplicatedProfilesForSuggestion,
            address_data().GetProfiles().size());
  ASSERT_EQ(suggested_profiles.size(), kMaxDeduplicatedProfilesForSuggestion);
}

// Deduping takes noticeable time when there are more than 50 profiles.
// Therefore, keep only the 50 first pre-dedupe matching profiles.
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_ProfilesLimit) {
  std::vector<AutofillProfile> profiles;
  for (size_t i = 0; i < kMaxPrefixMatchedProfilesForSuggestion; ++i) {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);

    test::SetProfileInfo(&profile,
                         test::SetProfileInfoOptionsBuilder()
                             .with_first_name("Marion")
                             .with_middle_name("Mitchell")
                             .with_last_name("Morrison")
                             .with_email("johnwayne@me.xyz")
                             .with_company("Fox")
                             .with_address1(base::StringPrintf(
                                 "%zu123 Zoo St.\nSecond Line\nThird line", i))
                             .with_address2("unit 5")
                             .with_city("Hollywood")
                             .with_state("CA")
                             .with_zipcode("91601")
                             .with_country("US")
                             .with_phone("12345678910")
                             .Build());

    // Set ranking score such that they appear before the "last" profile (added
    // next).
    profile.usage_history().set_use_count(12);
    profile.usage_history().set_use_date(base::Time::Now() - base::Days(1));

    address_data().AddProfile(profile);
    profiles.push_back(profile);
  }

  // Add another profile that matches, but that will get stripped out.
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile, test::SetProfileInfoOptionsBuilder()
                    .with_first_name("Marie")
                    .with_middle_name("Mitchell")
                    .with_last_name("Morrison")
                    .with_email("johnwayne@me.xyz")
                    .with_company("Fox")
                    .with_address1("000 Zoo St.\nSecond Line\nThird line")
                    .with_address2("unit 5")
                    .with_city("Hollywood")
                    .with_state("CA")
                    .with_zipcode("91601")
                    .with_country("US")
                    .with_phone("12345678910")
                    .Build());
  profile.usage_history().set_use_count(1);
  profile.usage_history().set_use_date(base::Time::Now() - base::Days(7));
  address_data().AddProfile(profile);

  std::vector<AutofillProfile> suggested_profiles = GetProfilesToSuggestForTest(
      address_data(), test::GetFormFieldData({.value = u"Ma"}), NAME_FIRST, {});

  ASSERT_EQ(kMaxPrefixMatchedProfilesForSuggestion + 1,
            address_data().GetProfiles().size());
  EXPECT_THAT(suggested_profiles,
              ElementsAre(HasRawInfo(NAME_FIRST,
                                     profiles.front().GetRawInfo(NAME_FIRST))));
}

// Tests that GetProfilesToSuggest orders its suggestions based on the
// ranking formula.
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_Ranking) {
  // Set up the profiles. They are named with number suffixes X so the X is the
  // order in which they should be ordered by the ranking formula.
  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile3, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion3")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  profile3.usage_history().set_use_date(base::Time::Now() - base::Days(1));
  profile3.usage_history().set_use_count(5);
  address_data().AddProfile(profile3);

  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile1, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion1")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  profile1.usage_history().set_use_date(base::Time::Now() - base::Days(1));
  profile1.usage_history().set_use_count(10);
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile2, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion2")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  profile2.usage_history().set_use_date(base::Time::Now() - base::Days(15));
  profile2.usage_history().set_use_count(300);
  address_data().AddProfile(profile2);

  std::vector<AutofillProfile> suggested_profiles = GetProfilesToSuggestForTest(
      address_data(), test::GetFormFieldData({.value = u"Ma"}), NAME_FIRST, {});
  EXPECT_THAT(suggested_profiles,
              ElementsAre(HasRawInfo(NAME_FIRST, u"Marion1"),
                          HasRawInfo(NAME_FIRST, u"Marion2"),
                          HasRawInfo(NAME_FIRST, u"Marion3")));
}

// Tests that GetProfilesToSuggest returns all profiles suggestions.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_NumberOfSuggestions) {
  // Set up 3 different profiles.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile1, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion1")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile2, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion2")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  address_data().AddProfile(profile2);

  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile3, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion3")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  address_data().AddProfile(profile3);

  // Verify that all the profiles are suggested.
  std::vector<AutofillProfile> suggested_profiles = GetProfilesToSuggestForTest(
      address_data(), FormFieldData(), NAME_FIRST, {});
  EXPECT_EQ(suggested_profiles.size(), 3U);
}

// Tests that phone number types are correctly deduplicated for suggestions.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_PhoneNumberDeduplication) {
  // Set up 2 different profiles.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile1.SetRawInfo(NAME_FULL, u"First Middle Last");
  profile1.SetRawInfo(PHONE_HOME_WHOLE_NUMBER, u"+491601234567");
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile2.SetRawInfo(NAME_FULL, u"First Middle Last");
  profile2.SetRawInfo(PHONE_HOME_WHOLE_NUMBER, u"+491607654321");
  address_data().AddProfile(profile2);

  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                    {NAME_FULL, PHONE_HOME_WHOLE_NUMBER});
    EXPECT_EQ(suggested_profiles.size(), 2U);
  }
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(
            address_data(), FormFieldData(), NAME_FULL,
            {NAME_FULL, PHONE_HOME_COUNTRY_CODE, PHONE_HOME_CITY_AND_NUMBER});
    EXPECT_EQ(suggested_profiles.size(), 2U);
  }
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                    {NAME_FULL, PHONE_HOME_COUNTRY_CODE,
                                     PHONE_HOME_CITY_CODE, PHONE_HOME_NUMBER});
    EXPECT_EQ(suggested_profiles.size(), 2U);
  }
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(
            address_data(), FormFieldData(), NAME_FULL,
            {NAME_FULL, PHONE_HOME_COUNTRY_CODE, PHONE_HOME_CITY_CODE});
    EXPECT_EQ(suggested_profiles.size(), 1U);
  }
}

// Tests that deduplication of profiles having the same name works as expected.
// This is a regression test (See the long discussion in crbug.com/443243342).
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_NameDeduplication) {
  constexpr std::u16string_view kName = u"王磊";

  // Set up 2 different profiles.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile1.SetRawInfo(NAME_FULL, kName);
  profile1.SetRawInfo(ADDRESS_HOME_COUNTRY, u"US");
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile2.SetRawInfo(NAME_FULL, kName);
  profile2.SetRawInfo(ADDRESS_HOME_COUNTRY, u"DE");
  address_data().AddProfile(profile2);

  std::vector<AutofillProfile> suggested_profiles = GetProfilesToSuggestForTest(
      address_data(), FormFieldData(), NAME_FULL, {NAME_FULL});
  EXPECT_EQ(suggested_profiles.size(), 1U);
}

// Tests that whitespaces and punctuation are properly ignored for the
// deduplication of suggestions for non-email fields.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_WhitespaceAndPunctuationDeduplication) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile1.SetRawInfo(NAME_FULL, u"First Middle Last");
  profile1.SetRawInfo(EMAIL_ADDRESS, u"first.last@gmail.com");
  profile1.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS, u"Some St 123");
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile2.SetRawInfo(NAME_FULL, u"First Middle  Last");
  profile2.SetRawInfo(EMAIL_ADDRESS, u"first.last@gmail.com");
  profile2.SetRawInfo(ADDRESS_HOME_STREET_ADDRESS, u"Some St. 123");
  address_data().AddProfile(profile2);

  std::vector<AutofillProfile> suggested_profiles =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                  {NAME_FULL, ADDRESS_HOME_STREET_ADDRESS});
  EXPECT_EQ(suggested_profiles.size(), 1U);
}

// Tests that email addresses are not deduplicated if they contain different
// punctuation characters.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_EmailNoDeduplicationPunctuationDifferences) {
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile1.SetRawInfo(NAME_FULL, u"First Middle Last");
  profile1.SetRawInfo(EMAIL_ADDRESS, u"test.abc@gmail.com");
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile2.SetRawInfo(NAME_FULL, u"First Middle Last");
  profile2.SetRawInfo(EMAIL_ADDRESS, u"testabc@gmail.com");
  address_data().AddProfile(profile2);

  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile3.SetRawInfo(NAME_FULL, u"First Middle Last");
  profile3.SetRawInfo(EMAIL_ADDRESS, u"testabc+xyz@gmail.com");
  address_data().AddProfile(profile3);

  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                    {NAME_FULL});
    EXPECT_EQ(suggested_profiles.size(), 1U);
  }
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                    {NAME_FULL, EMAIL_ADDRESS});
    EXPECT_EQ(suggested_profiles.size(), 3U);
  }
}

// Tests that disused profiles are suppressed when suppression is enabled and
// the input field is empty.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_SuppressDisusedProfilesOnEmptyField) {
  // Set up 2 different profiles.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile1, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion1")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("123 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  profile1.usage_history().set_use_date(base::Time::Now() - base::Days(200));
  profile1.usage_history().set_modification_date(base::Time::Now() -
                                                 base::Days(200));
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile2, test::SetProfileInfoOptionsBuilder()
                     .with_first_name("Marion2")
                     .with_middle_name("Mitchell")
                     .with_last_name("Morrison")
                     .with_email("johnwayne@me.xyz")
                     .with_company("Fox")
                     .with_address1("456 Zoo St.\nSecond Line\nThird line")
                     .with_address2("unit 5")
                     .with_city("Hollywood")
                     .with_state("CA")
                     .with_zipcode("91601")
                     .with_country("US")
                     .with_phone("12345678910")
                     .Build());
  profile2.usage_history().set_use_date(base::Time::Now() - base::Days(20));
  profile2.usage_history().set_modification_date(base::Time::Now() -
                                                 base::Days(20));
  address_data().AddProfile(profile2);

  // Query with empty string only returns profile2.
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(), FormFieldData(),
                                    ADDRESS_HOME_STREET_ADDRESS, {});
    EXPECT_EQ(suggested_profiles.size(), 1U);
  }

  // Query with non-alpha-numeric string only returns profile2.
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(),
                                    test::GetFormFieldData({.value = u"--"}),
                                    ADDRESS_HOME_STREET_ADDRESS, {});
    EXPECT_EQ(suggested_profiles.size(), 1U);
  }

  // Query with prefix for profile1 returns profile1.
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(),
                                    test::GetFormFieldData({.value = u"123"}),
                                    ADDRESS_HOME_STREET_ADDRESS, {});
    EXPECT_THAT(suggested_profiles,
                ElementsAre(HasRawInfo(NAME_FIRST, u"Marion1")));
  }

  // Query with prefix for profile2 returns profile2.
  {
    std::vector<AutofillProfile> suggested_profiles =
        GetProfilesToSuggestForTest(address_data(),
                                    test::GetFormFieldData({.value = u"456"}),
                                    ADDRESS_HOME_STREET_ADDRESS, {});
    EXPECT_THAT(suggested_profiles,
                ElementsAre(HasRawInfo(NAME_FIRST, u"Marion2")));
  }
}

// Give two suggestions with the same name, and no other field to compare.
// Expect only one unique suggestion.
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_SingleDedupe) {
  AutofillProfile profile_1 = test::GetFullProfile();
  profile_1.usage_history().set_use_count(10);
  AutofillProfile profile_2 = test::GetFullProfile();
  address_data().AddProfile(profile_1);
  address_data().AddProfile(profile_2);

  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FIRST,
                                  {});

  ASSERT_EQ(profiles_to_suggest.size(), 1U);
}

// Given two suggestions with the same name and one with a different, and also
// last name field to compare, Expect all profiles listed as unique suggestions.
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_MultipleDedupe) {
  std::vector<AutofillProfile> profiles(
      3, AutofillProfile(i18n_model_definition::kLegacyHierarchyCountryCode));
  profiles[0].SetRawInfo(NAME_FIRST, u"Bob");
  profiles[0].SetRawInfo(NAME_LAST, u"Morrison");
  profiles[0].usage_history().set_use_count(10);
  address_data().AddProfile(profiles[0]);

  profiles[1].SetRawInfo(NAME_FIRST, u"Bob");
  profiles[1].SetRawInfo(NAME_LAST, u"Parker");
  profiles[1].usage_history().set_use_count(5);
  address_data().AddProfile(profiles[1]);

  profiles[2].SetRawInfo(NAME_FIRST, u"Mary");
  profiles[2].SetRawInfo(NAME_LAST, u"Parker");
  address_data().AddProfile(profiles[2]);

  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FIRST,
                                  {NAME_FIRST, NAME_LAST});

  EXPECT_EQ(profiles_to_suggest.size(), 3U);
}

// Test the limit of number of deduplicated profiles.
TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_DedupeLimit) {
  std::vector<AutofillProfile> profiles;
  for (size_t i = 0; i < kMaxDeduplicatedProfilesForSuggestion + 1; ++i) {
    AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
    profile.SetRawInfo(NAME_FULL,
                       base::UTF8ToUTF16(base::StringPrintf("Bob %zu Doe", i)));
    profile.usage_history().set_use_count(
        kMaxDeduplicatedProfilesForSuggestion + 10 - i);
    profiles.push_back(profile);
    address_data().AddProfile(profile);
  }

  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                  {NAME_FULL});

  ASSERT_EQ(profiles_to_suggest.size(), kMaxDeduplicatedProfilesForSuggestion);

  // All profiles are different.
  for (size_t i = 0; i < profiles_to_suggest.size(); ++i) {
    EXPECT_EQ(profiles_to_suggest[i].guid(), profiles[i].guid()) << i;
  }
}

TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_EmptyMatchingProfiles) {
  ASSERT_EQ(GetProfilesToSuggestForTest(address_data(), FormFieldData(),
                                        NAME_FIRST, {})
                .size(),
            0U);
}

// Tests that `kAccount` profiles are preferred over `kLocalOrSyncable` profile
// in case of a duplicate.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_kAccountPrecedence) {
  // Create two profiles that only differ by their record type.
  AutofillProfile profile_1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile_1.SetRawInfo(NAME_FULL, u"First Last");
  test_api(profile_1).set_record_type(AutofillProfile::RecordType::kAccount);
  address_data().AddProfile(profile_1);

  AutofillProfile profile_2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile_2.SetRawInfo(NAME_FULL, u"First Last");
  test_api(profile_2).set_record_type(
      AutofillProfile::RecordType::kLocalOrSyncable);
  // Set high use count for profile 2 so that it has greater ranking than
  // profile_1
  profile_2.usage_history().set_use_count(100);
  address_data().AddProfile(profile_2);

  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                  {NAME_FULL});

  EXPECT_THAT(
      profiles_to_suggest,
      ElementsAre(AllOf(Property(&AutofillProfile::guid, profile_1.guid()),
                        Property(&AutofillProfile::record_type,
                                 AutofillProfile::RecordType::kAccount))));
}

TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_GetMatchingProfile) {
  AutofillProfile marion_profile(
      i18n_model_definition::kLegacyHierarchyCountryCode);
  marion_profile.SetRawInfo(NAME_FIRST, u"Marion");
  address_data().AddProfile(marion_profile);

  AutofillProfile bob_profile(
      i18n_model_definition::kLegacyHierarchyCountryCode);
  bob_profile.SetRawInfo(NAME_FIRST, u"Bob");
  address_data().AddProfile(bob_profile);

  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(),
                                  test::GetFormFieldData({.value = u"Mar"}),
                                  NAME_FIRST, {});

  EXPECT_THAT(
      profiles_to_suggest,
      ElementsAre(Property(&AutofillProfile::guid, marion_profile.guid())));
}

TEST_F(AddressSuggestionGeneratorTest, GetProfilesToSuggest_NoMatchingProfile) {
  AutofillProfile bob_profile(
      i18n_model_definition::kLegacyHierarchyCountryCode);
  bob_profile.SetRawInfo(NAME_FIRST, u"Bob");
  address_data().AddProfile(bob_profile);

  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(),
                                  test::GetFormFieldData({.value = u"Mar"}),
                                  NAME_FIRST, {});

  ASSERT_TRUE(profiles_to_suggest.empty());
}

TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_EmptyProfilesInput) {
  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FIRST,
                                  {});

  ASSERT_TRUE(profiles_to_suggest.empty());
}

// Tests that disused profiles get removed, but that this doesn't affect the
// first few profiles in the list.
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_RemoveDisusedProfiles) {
  base::Time kDisusedTime =
      base::Time::Now() - kDisusedDataModelTimeDelta - base::Days(1);

  AutofillProfile profile_1 = test::GetFullProfile();
  AutofillProfile profile_2 = test::GetFullProfile2();
  profile_1.usage_history().set_use_count(10);
  profile_1.usage_history().set_modification_date(kDisusedTime);
  profile_1.usage_history().set_use_date(kDisusedTime);
  profile_2.usage_history().set_use_count(1);
  profile_2.usage_history().set_modification_date(kDisusedTime);
  profile_2.usage_history().set_use_date(kDisusedTime);
  address_data().AddProfile(profile_1);
  address_data().AddProfile(profile_2);

  base::HistogramTester histogram_tester;
  std::vector<AutofillProfile> profiles_to_suggest =
      GetProfilesToSuggestForTest(address_data(), FormFieldData(), NAME_FULL,
                                  {NAME_FULL});

  EXPECT_THAT(profiles_to_suggest,
              ElementsAre(Property(&AutofillProfile::guid, profile_1.guid())));
  histogram_tester.ExpectUniqueSample(kAddressesSuppressedHistogramName, 1, 1);
}

// Tests that disused profiles stop being disused
TEST_F(AddressSuggestionGeneratorTest,
       GetProfilesToSuggest_DisusedProfiles_ResetWhenUpdatingProfiles) {
  base::Time kDisusedTime =
      base::Time::Now() - kDisusedDataModelTimeDelta - base::Days(1);

  AutofillProfile profile_1 = test::GetFullProfile();
  AutofillProfile profile_2 = test::GetFullProfile2();
  profile_1.usage_history().set_modification_date(kDisusedTime);
  profile_1.usage_history().set_use_date(base::Time::Now());
  profile_2.usage_history().set_modification_date(kDisusedTime);
  profile_2.usage_history().set_use_date(kDisusedTime);
  address_data().AddProfile(profile_1);
  address_data().AddProfile(profile_2);

  // Expect to get one hidden profile because `profile_2` is disused.
  ASSERT_EQ(GetProfilesToSuggestForTest(address_data(), FormFieldData(),
                                        NAME_FULL, {NAME_FULL})
                .size(),
            1u);

  // Simulate that `profile_2` was somehow updated (could be either through the
  // settings page or through accepting an update prompt).
  profile_2.SetRawInfo(NAME_FULL, u"Modified Name");
  // This is needed because `TestAddressDataManager::UpdateProfile()` doesn't
  // simulate date modifications. In reality this is done by simply calling
  // `AddressDataManager::UpdateProfile()`.
  profile_2.usage_history().set_modification_date(base::Time::Now());
  address_data().UpdateProfile(profile_2);

  // Expect now to see both profiles since the modification of `profile_2` means
  // that it is a relevant profile.
  EXPECT_EQ(GetProfilesToSuggestForTest(address_data(), FormFieldData(),
                                        NAME_FULL, {NAME_FULL})
                .size(),
            2u);
}

TEST_F(AddressSuggestionGeneratorTest, CreateSuggestionsFromProfiles) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile, test::SetProfileInfoOptionsBuilder()
                    .with_first_name("Marion")
                    .with_middle_name("Mitchell")
                    .with_last_name("Morrison")
                    .with_email("johnwayne@me.xyz")
                    .with_company("Fox")
                    .with_address1("123 Zoo St.\nSecond Line\nThird line")
                    .with_address2("unit 5")
                    .with_city("Hollywood")
                    .with_state("CA")
                    .with_zipcode("91601")
                    .with_country("US")
                    .with_phone("12345678910")
                    .Build());
  FormFieldData triggering_field;
  triggering_field.set_label(u"Street address");

  std::vector<Suggestion> suggestions = CreateSuggestionsFromProfilesForTest(
      {profile}, {ADDRESS_HOME_STREET_ADDRESS}, SuggestionType::kAddressEntry,
      ADDRESS_HOME_STREET_ADDRESS, triggering_field);
  ASSERT_FALSE(suggestions.empty());
  EXPECT_EQ(suggestions[0].main_text.value,
            u"123 Zoo St., Second Line, Third line, unit 5");
}

TEST_F(AddressSuggestionGeneratorTest,
       CreateSuggestionsFromProfiles_PhoneSubstring) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(
      &profile, test::SetProfileInfoOptionsBuilder()
                    .with_first_name("Marion")
                    .with_middle_name("Mitchell")
                    .with_last_name("Morrison")
                    .with_email("johnwayne@me.xyz")
                    .with_company("Fox")
                    .with_address1("123 Zoo St.\nSecond Line\nThird line")
                    .with_address2("unit 5")
                    .with_city("Hollywood")
                    .with_state("CA")
                    .with_zipcode("91601")
                    .with_country("US")
                    .with_phone("12345678910")
                    .Build());
  FormFieldData triggering_field;
  triggering_field.set_label(u"Phone");

  std::vector<Suggestion> suggestions = CreateSuggestionsFromProfilesForTest(
      {profile}, {PHONE_HOME_WHOLE_NUMBER}, SuggestionType::kAddressEntry,
      PHONE_HOME_WHOLE_NUMBER, triggering_field);
  ASSERT_FALSE(suggestions.empty());
  EXPECT_EQ(suggestions[0].main_text.value, u"+1 234-567-8910");
}

// Tests that the suggestion text for
// `PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX` is formatted the same way
// as `PHONE_HOME_CITY_AND_NUMBER`, but without the trunk prefix.
TEST_F(AddressSuggestionGeneratorTest,
       CreateSuggestionsFromProfiles_PhoneNumberWithoutTrunkPrefix) {
  AutofillProfile profile(AddressCountryCode("US"));
  profile.SetRawInfo(PHONE_HOME_WHOLE_NUMBER, u"+4930123456");

  auto get_suggestions = [&](FieldType type) {
    return CreateSuggestionsFromProfilesForTest({profile}, {type},
                                                SuggestionType::kAddressEntry,
                                                type, FormFieldData());
  };
  EXPECT_THAT(get_suggestions(PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX),
              SuggestionVectorMainTextsAre(Suggestion::Text(
                  u"30 123456", Suggestion::Text::IsPrimary(true))));
  EXPECT_THAT(get_suggestions(PHONE_HOME_CITY_AND_NUMBER),
              SuggestionVectorMainTextsAre(Suggestion::Text(
                  u"030 123456", Suggestion::Text::IsPrimary(true))));
}

// Verifies that `kAutofillOmitOptionalTrunkPrefix` omits the leading '0' from
// `PHONE_HOME_CITY_AND_NUMBER` suggestion main text only for Indian (+91)
// numbers.
TEST_F(AddressSuggestionGeneratorTest,
       CreateSuggestionsFromProfiles_OmitOptionalTrunkPrefix) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillOmitOptionalTrunkPrefix);
  auto get_suggestions = [&](std::string_view country,
                             std::u16string_view phone) {
    AutofillProfile profile{AddressCountryCode(std::string(country))};
    profile.SetRawInfo(PHONE_HOME_WHOLE_NUMBER, phone);
    return CreateSuggestionsFromProfilesForTest(
        {profile}, {PHONE_HOME_CITY_AND_NUMBER}, SuggestionType::kAddressEntry,
        PHONE_HOME_CITY_AND_NUMBER, FormFieldData());
  };
  EXPECT_THAT(get_suggestions("IN", u"+91 98765 43210"),
              SuggestionVectorMainTextsAre(Suggestion::Text(
                  u"98765 43210", Suggestion::Text::IsPrimary(true))));
  EXPECT_THAT(get_suggestions("US", u"+91 98765 43210"),
              SuggestionVectorMainTextsAre(Suggestion::Text(
                  u"98765 43210", Suggestion::Text::IsPrimary(true))));
  EXPECT_THAT(get_suggestions("IN", u"+49 30 123456"),
              SuggestionVectorMainTextsAre(Suggestion::Text(
                  u"030 123456", Suggestion::Text::IsPrimary(true))));
}

// Tests that suggestions are not offered on non address fields.
TEST_F(AddressSuggestionGeneratorTest, NotAddressField) {
  AutofillProfile profile1 = test::GetFullProfile();
  address_data().AddProfile(profile1);

  FormFieldData triggering_field;
  EXPECT_THAT(GetSuggestionsForProfiles(triggering_field, PASSWORD), IsEmpty());
  EXPECT_THAT(GetSuggestionsForProfiles(triggering_field, UNKNOWN_TYPE),
              IsEmpty());
}

// Tests that suggestions are filtered by the triggering field's value.
TEST_F(AddressSuggestionGeneratorTest, PrefixMatching) {
  AutofillProfile profile1 = test::GetFullProfile();
  AutofillProfile profile2 = test::GetFullProfile2();
  address_data().AddProfile(profile1);
  address_data().AddProfile(profile2);

  // Create a triggering field those value prefix-matches `profile1`, but not
  // `profile2`.
  FormFieldData triggering_field;
  triggering_field.set_value(profile1.GetRawInfo(NAME_FIRST));
  ASSERT_FALSE(profile2.GetRawInfo(NAME_FIRST)
                   .starts_with(profile1.GetRawInfo(NAME_FIRST)));

  // Expect that suggestions are prefix matched.
  std::vector<Suggestion> address_suggestions =
      GetSuggestionsForProfiles(triggering_field, NAME_FIRST);
  EXPECT_EQ(address_suggestions.size(), 3ul);
  EXPECT_THAT(address_suggestions, ContainsAddressFooterSuggestions());
}

// Tests that perform no prefix matching for select fields.
TEST_F(AddressSuggestionGeneratorTest, SelectField_NoPrefixMatching) {
  AutofillProfile profile1 = test::GetFullProfile();
  AutofillProfile profile2 = test::GetFullCanadianProfile();
  address_data().AddProfile(profile1);
  address_data().AddProfile(profile2);

  // Create a triggering field that does not prefix-match either `profile1` or
  // `profile2`.
  FormFieldData triggering_field;
  triggering_field.set_form_control_type(FormControlType::kSelectOne);
  triggering_field.set_value(u"random text");
  ASSERT_NE(profile1.GetRawInfo(ADDRESS_HOME_COUNTRY),
            triggering_field.value());
  ASSERT_NE(profile2.GetRawInfo(ADDRESS_HOME_COUNTRY),
            triggering_field.value());

  // Expect that suggestions are not prefix matched.
  std::vector<Suggestion> address_suggestions =
      GetSuggestionsForProfiles(triggering_field, ADDRESS_HOME_COUNTRY);
  EXPECT_THAT(address_suggestions, SizeIs(4));
  EXPECT_THAT(address_suggestions, ContainsAddressFooterSuggestions());
}

// Tests that the field by field filling suggestions are filtered in a way that
// suggestions matching the same value as the field's content should be
// excluded, except when that suggestion is the only one, then it should not be.
TEST_F(AddressSuggestionGeneratorTest,
       RemoveFieldByFieldFillingSuggestionsMatchingFieldContent) {
  AutofillProfile profile1 = test::GetFullProfile();
  AutofillProfile profile2 = test::GetFullProfile2();
  address_data().AddProfile(profile1);
  address_data().AddProfile(profile2);

  // Create a form with a field that was autofilled with `profile1`.
  const FormData form = test::GetFormData(
      {.fields = {{.value = profile1.GetRawInfo(NAME_FULL),
                   .is_autofilled_according_to_renderer = true}}});

  FormStructure form_structure(form);
  AutofillField* trigger_field = form_structure.field(0);
  trigger_field->AddFieldModifier(FieldModifier::kAutofill);
  trigger_field->set_filling_product(FillingProduct::kAddress);

  // Expect that only the second address yields a suggestion because the first
  // one would be removed for exactly matching the field's content.
  EXPECT_THAT(
      GetSuggestionsForProfiles(form_structure, trigger_field->global_id(),
                                {NAME_FULL}),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                                   profile2.GetRawInfo(NAME_FULL)),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kUndo),
                  EqualsSuggestion(SuggestionType::kManageAddress)));

  // Remove the second address so that the used-for-filling address becomes the
  // only address in storage.
  address_data().RemoveProfile(profile2.guid());

  // Expect here that the first address yields a suggestion regardless, because
  // otherwise there would be no address suggestions at all and we would not
  // show the popup, making the user unable to use the footer suggestions.
  EXPECT_THAT(
      GetSuggestionsForProfiles(form_structure, trigger_field->global_id(),
                                {NAME_FULL}),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                                   profile1.GetRawInfo(NAME_FULL)),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kUndo),
                  EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests that filtering of same value is sensitive to changes in value that are
// usually discarded by our value normalization logic.
TEST_F(
    AddressSuggestionGeneratorTest,
    RemoveFieldByFieldFillingSuggestionsMatchingFieldContent_NoNormalization) {
  AutofillProfile profile1 = test::GetFullProfile();
  AutofillProfile profile2 = test::GetFullProfile2();
  profile1.SetRawInfo(NAME_FULL, u"Test Name");
  profile2.SetRawInfo(NAME_FULL, u"Tést Name");
  address_data().AddProfile(profile1);
  address_data().AddProfile(profile2);

  // Create a form with a field that was autofilled with `profile1`.
  const FormData form = test::GetFormData(
      {.fields = {{.value = profile1.GetRawInfo(NAME_FULL),
                   .is_autofilled_according_to_renderer = true}}});
  FormStructure form_structure(form);
  AutofillField& trigger_field = *form_structure.field(0);
  trigger_field.AddFieldModifier(FieldModifier::kAutofill);
  trigger_field.set_filling_product(FillingProduct::kAddress);

  // Expect that only the second address yields a suggestion because the first
  // one would be removed for exactly matching the field's content, even though
  // the two values are equal up to normalization.
  EXPECT_THAT(
      GetSuggestionsForProfiles(form_structure, trigger_field.global_id(),
                                {NAME_FULL}),
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                                   u"Tést Name"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kUndo),
                  EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests that Home/Work suggestions are correctly generated.
TEST_F(AddressSuggestionGeneratorTest, TestAddressSuggestion_HomeAndWork) {
  AutofillProfile profile_default = test::GetFullProfile();
  AutofillProfile profile_home = test::GetFullProfile();
  AutofillProfile profile_work = test::GetFullProfile();

  test_api(profile_home)
      .set_record_type(AutofillProfile::RecordType::kAccountHome);
  test_api(profile_work)
      .set_record_type(AutofillProfile::RecordType::kAccountWork);

  FormFieldData triggering_field_name;
  triggering_field_name.set_label(u"Name");

  std::vector<Suggestion> suggestions = CreateSuggestionsFromProfilesForTest(
      {profile_default, profile_home, profile_work}, {NAME_FIRST, NAME_LAST},
      SuggestionType::kAddressEntry, NAME_FIRST, triggering_field_name);

  raw_ptr<const base::Feature> kIphFeature =
      &feature_engagement::kIPHAutofillHomeWorkProfileSuggestionFeature;
  EXPECT_THAT(
      suggestions,
      ElementsAre(
          AllOf(HasIcon(Suggestion::Icon::kAccount), HasNoIphFeature(),
                Field(&Suggestion::voice_over, std::nullopt)),
          AllOf(HasIcon(Suggestion::Icon::kHome), HasIphFeature(kIphFeature),
                Field(&Suggestion::voice_over, Optional(Not(IsEmpty())))),
          AllOf(HasIcon(Suggestion::Icon::kWork), HasIphFeature(kIphFeature),
                Field(&Suggestion::voice_over, Optional(Not(IsEmpty()))))));

  FormFieldData triggering_field_email;
  triggering_field_email.set_label(u"Email");

  suggestions = CreateSuggestionsFromProfilesForTest(
      {profile_default, profile_home, profile_work}, {NAME_FIRST, NAME_LAST},
      SuggestionType::kAddressEntry, EMAIL_ADDRESS, triggering_field_email);

  // If trigger field is email address, don't show home and work icons.
  EXPECT_THAT(suggestions, Each(AllOf(HasIcon(Suggestion::Icon::kEmail),
                                      HasNoIphFeature())));
}

// Tests that AccountNameEmail has IPH feature.
TEST_F(AddressSuggestionGeneratorTest,
       TestAddressSuggestion_AccountNameEmailIph) {
  AutofillProfile profile_account_name_email = test::GetFullProfile();
  profile_account_name_email.SetRawInfo(EMAIL_ADDRESS, u"hoa@gmail.com");

  test_api(profile_account_name_email)
      .set_record_type(AutofillProfile::RecordType::kAccountNameEmail);

  FormFieldData triggering_field_name;
  triggering_field_name.set_label(u"Name");

  std::vector<Suggestion> suggestions = CreateSuggestionsFromProfilesForTest(
      {profile_account_name_email}, {NAME_FIRST, NAME_LAST},
      SuggestionType::kAddressEntry, NAME_FIRST, triggering_field_name);

  raw_ptr<const base::Feature> kIphFeature =
      &feature_engagement::kIPHAutofillAccountNameEmailSuggestionFeature;
  EXPECT_THAT(suggestions,
              ElementsAre(AllOf(HasIcon(Suggestion::Icon::kAccount),
                                HasIphFeature(kIphFeature))));

  FormFieldData triggering_field_email;
  triggering_field_email.set_label(u"Email");

  suggestions = CreateSuggestionsFromProfilesForTest(
      {profile_account_name_email}, {NAME_FIRST, NAME_LAST},
      SuggestionType::kAddressEntry, EMAIL_ADDRESS, triggering_field_email);
  EXPECT_THAT(suggestions, ElementsAre(HasIphFeature(kIphFeature)));
}

#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
TEST_F(AddressSuggestionGeneratorTest, UndoAutofillOnAddressForm) {
  address_data().AddProfile(test::GetFullProfile());
  const FormData form = test::GetFormData(
      {.fields = {{.is_autofilled_according_to_renderer = true}}});
  FormStructure form_structure(form);
  AutofillField& trigger_field = *form_structure.field(0);
  trigger_field.AddFieldModifier(FieldModifier::kAutofill);
  trigger_field.set_filling_product(FillingProduct::kAddress);
  std::vector<Suggestion> suggestions = GetSuggestionsForProfiles(
      form_structure, trigger_field.global_id(), {NAME_FIRST});
  EXPECT_THAT(
      suggestions,
      ElementsAre(EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(
                      SuggestionType::kUndo,
                      l10n_util::GetStringUTF16(IDS_AUTOFILL_UNDO_MENU_ITEM),
                      Suggestion::Icon::kUndo),
                  EqualsManageAddressesSuggestion()));
}
#endif

TEST_F(AddressSuggestionGeneratorTest,
       TestAddressSuggestion_AddressField_ReturnSuggestion) {
  AutofillProfile profile = test::GetFullProfile();
  autofill_client()->set_test_addresses({profile});
  std::vector<Suggestion> suggestions =
      GetSuggestionsForProfiles(FormFieldData(), NAME_FIRST);

  // There should be one `SuggestionType::kDevtoolsTestAddresses`, one
  // `SuggestionType::kSeparator` and one `SuggestionType::kManageAddress`.
  ASSERT_THAT(suggestions,
              SuggestionVectorIdsAre(SuggestionType::kDevtoolsTestAddresses,
                                     SuggestionType::kSeparator,
                                     SuggestionType::kManageAddress));
  EXPECT_EQ(suggestions[0].main_text.value, u"Developer tools");
  EXPECT_EQ(suggestions[0].icon, Suggestion::Icon::kCode);
  EXPECT_EQ(suggestions[0].children.size(), 3u);
  EXPECT_FALSE(suggestions[0].IsAcceptable());

  // The suggestion should have 3 children:
  // 1. Gives users feedback about what the children suggestions mean.
  // 2. Line separator.
  // 3. The actual test address for the US.
  EXPECT_EQ(suggestions[0].children[0].type,
            SuggestionType::kDevtoolsTestAddressByCountry);
  EXPECT_EQ(suggestions[0].children[1].type, SuggestionType::kSeparator);
  const Suggestion& test_address_child = suggestions[0].children.back();
  EXPECT_EQ(test_address_child.main_text.value, u"United States");
  EXPECT_EQ(test_address_child.GetPayload<Suggestion::AutofillProfilePayload>()
                .guid.value(),
            profile.guid());
  EXPECT_EQ(test_address_child.type, SuggestionType::kDevtoolsTestAddressEntry);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Text fixture for label generation related tests. Parameterized by triggering
// field type since how we build labels depends highly on it.
class AddressLabelSuggestionGeneratorTest
    : public AddressSuggestionGeneratorTest,
      public testing::WithParamInterface<FieldType> {
 public:
  std::u16string GetFullFormFillingLabel(const AutofillProfile& profile) {
    // Phone fields are a snow flake, they contain both `NAME_FULL` and
    // `ADDRESS_HOME_LINE1`.
    const std::u16string label_applied_to_phone_fields =
        profile.GetRawInfo(NAME_FULL) + u", " +
        profile.GetRawInfo(ADDRESS_HOME_LINE1);
    return GetTriggeringFieldType() == ADDRESS_HOME_STREET_ADDRESS
               ? profile.GetRawInfo(NAME_FULL)
           : GetTriggeringFieldType() == PHONE_HOME_WHOLE_NUMBER
               ? label_applied_to_phone_fields
               : profile.GetRawInfo(ADDRESS_HOME_LINE1);
  }

  FieldType GetTriggeringFieldType() const { return GetParam(); }
};



// Tests that suggestions for alternative name fields have the alternative name
// as the main text.
TEST_F(AddressLabelSuggestionGeneratorTest,
       CreateSuggestionsFromProfiles_AlternativeNameFieldMainText) {
  AutofillProfile profile(AddressCountryCode("JP"));
  test::SetProfileInfo(&profile, test::SetProfileInfoOptionsBuilder()
                                     .with_first_name("firstName")
                                     .with_middle_name("middleName")
                                     .with_last_name("lastName")
                                     .with_email("mail@mail.com")
                                     .with_company("company")
                                     .with_address1("line1")
                                     .with_address2("line2")
                                     .with_city("city")
                                     .with_state("state")
                                     .with_zipcode("zip")
                                     .with_country("JP")
                                     .with_phone("phone")
                                     .Build());
  profile.SetRawInfo(ALTERNATIVE_GIVEN_NAME, u"あおい");
  profile.SetRawInfo(ALTERNATIVE_FAMILY_NAME, u"やまもと");
  profile.FinalizeAfterImport();
  FormFieldData triggering_field;
  triggering_field.set_label(u"Name");

  // Suggestions for alternative name fields should have the alternative name
  // as the main text.
  EXPECT_THAT(CreateSuggestionsFromProfilesForTest(
                  {profile}, {ALTERNATIVE_GIVEN_NAME, ALTERNATIVE_FAMILY_NAME},
                  SuggestionType::kAddressEntry, ALTERNATIVE_GIVEN_NAME,
                  triggering_field),
              SuggestionVectorMainTextsAre(
                  Suggestion::Text(profile.GetRawInfo(ALTERNATIVE_GIVEN_NAME),
                                   Suggestion::Text::IsPrimary(true))));
}

// Tests that suggestions for alternative name fields with Katakana labels
// are transliterated to Katakana.
TEST_F(
    AddressLabelSuggestionGeneratorTest,
    CreateSuggestionsFromProfiles_TransliteratesHiraganaToKatakana_WhenLabelInKatakana) {
  AutofillProfile profile(AddressCountryCode("JP"));
  test::SetProfileInfo(&profile, test::SetProfileInfoOptionsBuilder()
                                     .with_first_name("firstName")
                                     .with_middle_name("middleName")
                                     .with_last_name("lastName")
                                     .with_email("mail@mail.com")
                                     .with_company("company")
                                     .with_address1("line1")
                                     .with_address2("line2")
                                     .with_city("city")
                                     .with_state("state")
                                     .with_zipcode("zip")
                                     .with_country("JP")
                                     .with_phone("phone")
                                     .Build());
  const std::u16string hiragana = u"はるか";
  const std::u16string katakana = u"ハルカ";
  profile.SetRawInfo(ALTERNATIVE_FAMILY_NAME, hiragana);
  profile.SetRawInfo(ALTERNATIVE_GIVEN_NAME, hiragana);
  profile.FinalizeAfterImport();
  FormFieldData triggering_field_with_katakana_label;
  triggering_field_with_katakana_label.set_label(katakana);

  const std::vector<Suggestion> suggestions =
      CreateSuggestionsFromProfilesForTest(
          {profile}, {ALTERNATIVE_GIVEN_NAME, ALTERNATIVE_FAMILY_NAME},
          SuggestionType::kAddressEntry, ALTERNATIVE_GIVEN_NAME,
          triggering_field_with_katakana_label);

  EXPECT_THAT(suggestions, SuggestionVectorMainTextsAre(Suggestion::Text(
                               katakana, Suggestion::Text::IsPrimary(true))));
}

// Tests that suggestions for alternative name fields with Hiragana labels
// are not transliterated to Katakana.
TEST_F(
    AddressLabelSuggestionGeneratorTest,
    CreateSuggestionsFromProfiles_DoesNotTransliterateHiraganaToKatakana_WhenLabelInHiragana) {
  AutofillProfile profile(AddressCountryCode("JP"));
  test::SetProfileInfo(&profile, test::SetProfileInfoOptionsBuilder()
                                     .with_first_name("firstName")
                                     .with_middle_name("middleName")
                                     .with_last_name("lastName")
                                     .with_email("mail@mail.com")
                                     .with_company("company")
                                     .with_address1("line1")
                                     .with_address2("line2")
                                     .with_city("city")
                                     .with_state("state")
                                     .with_zipcode("zip")
                                     .with_country("JP")
                                     .with_phone("phone")
                                     .Build());
  const std::u16string hiragana = u"はるか";
  profile.SetRawInfo(ALTERNATIVE_FAMILY_NAME, hiragana);
  profile.SetRawInfo(ALTERNATIVE_GIVEN_NAME, hiragana);
  profile.FinalizeAfterImport();
  FormFieldData triggering_field_with_hiragana_label;
  triggering_field_with_hiragana_label.set_label(hiragana);

  const std::vector<Suggestion> suggestions =
      CreateSuggestionsFromProfilesForTest(
          {profile}, {ALTERNATIVE_GIVEN_NAME, ALTERNATIVE_FAMILY_NAME},
          SuggestionType::kAddressEntry, ALTERNATIVE_GIVEN_NAME,
          triggering_field_with_hiragana_label);

  EXPECT_THAT(suggestions, SuggestionVectorMainTextsAre(Suggestion::Text(
                               hiragana, Suggestion::Text::IsPrimary(true))));
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_F(AddressSuggestionGeneratorTest, GeneratesSuggestions) {
  base::MockCallback<
      base::OnceCallback<void(SuggestionGenerator::ReturnedSuggestions)>>
      suggestions_generated_callback;

  AutofillProfile profile1 = test::GetFullProfile();
  address_data().AddProfile(profile1);

  // Create a form with one field, that expects a full name.
  FormFieldData field;
  FormData form_data;
  test_api(form_data).Append(field);
  std::unique_ptr<FormStructure> form_structure =
      std::make_unique<FormStructure>(form_data);
  test_api(*form_structure).SetFieldTypes({NAME_FULL});

  AddressSuggestionGenerator generator(
      mojom::AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_CALL(
      suggestions_generated_callback,
      Run(testing::Pair(
          SuggestionGenerator::SuggestionDataSource::kAddress,
          testing::ElementsAre(
              EqualsSuggestion(SuggestionType::kAddressEntry, u"John H. Doe"),
              EqualsSuggestion(SuggestionType::kSeparator),
              EqualsSuggestion(SuggestionType::kManageAddress)))));
  generator.GenerateSuggestions(form_data, field, form_structure.get(),
                                form_structure->field(0), *autofill_client(),
                                suggestions_generated_callback.Get());
}

// Test that no autofill suggestions are returned for a field with an
// unrecognized autocomplete attribute on desktop.
// On mobile, the keyboard accessory is shown unconditionally.
TEST_F(AddressSuggestionGeneratorTest, UnrecognizedAttribute) {
  AutofillProfile profile = test::GetFullProfile();
  address_data().AddProfile(profile);

  // Set up our form data.
  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FIRST, .autocomplete_attribute = "given-name"},
           {.role = NAME_MIDDLE},
           {.role = NAME_LAST, .autocomplete_attribute = "unrecognized"}}});

  std::vector<Suggestion> suggestions_given_name = GetSuggestionsForProfiles(
      form, form.fields()[0].global_id(), {NAME_FIRST, NAME_MIDDLE, NAME_LAST});
  EXPECT_FALSE(suggestions_given_name.empty());

  std::vector<Suggestion> suggestions_middle_name = GetSuggestionsForProfiles(
      form, form.fields()[1].global_id(), {NAME_FIRST, NAME_MIDDLE, NAME_LAST});
  EXPECT_FALSE(suggestions_middle_name.empty());

  std::vector<Suggestion> suggestions_unrecognized = GetSuggestionsForProfiles(
      form, form.fields()[2].global_id(), {NAME_FIRST, NAME_MIDDLE, NAME_LAST});
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_FALSE(suggestions_unrecognized.empty());
#else
  EXPECT_TRUE(suggestions_unrecognized.empty());
#endif
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(AddressSuggestionGeneratorTest, BlockSuggestionsAfterStrikeLimit) {
  AutofillProfile profile = test::GetFullProfile();
  address_data().AddProfile(profile);

  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FIRST, .autocomplete_attribute = "off"},
           {.role = NAME_LAST, .autocomplete_attribute = "family-name"}}});

  // Initially suggestions are returned.
  EXPECT_FALSE(GetSuggestionsForProfiles(form, form.fields()[0].global_id(),
                                         {NAME_FIRST, NAME_LAST})
                   .empty());
  EXPECT_FALSE(GetSuggestionsForProfiles(form, form.fields()[1].global_id(),
                                         {NAME_FIRST, NAME_LAST})
                   .empty());

  base::HistogramTester histogram_tester;

  // Add strikes to first field to block address suggestions.
  for (int i = 0; i < 3; ++i) {
    address_data().AddStrikeToBlockAddressSuggestions(
        CalculateFormSignature(form),
        CalculateFieldSignatureForField(form.fields()[0]), form.url());
  }

  // Check that no suggestions are returned for the first field now.
  EXPECT_TRUE(GetSuggestionsForProfiles(form, form.fields()[0].global_id(),
                                        {NAME_FIRST, NAME_LAST})
                  .empty());
  histogram_tester.ExpectBucketCount(
      "Autofill.Suggestion.StrikeSuppression.Address", 1, 1);

  // Suggestions are still returned for the second field.
  EXPECT_FALSE(GetSuggestionsForProfiles(form, form.fields()[1].global_id(),
                                         {NAME_FIRST, NAME_LAST})
                   .empty());

  // Clear strikes on the first field.
  address_data().ClearStrikesToBlockAddressSuggestions(
      CalculateFormSignature(form),
      CalculateFieldSignatureForField(form.fields()[0]), form.url());

  // Suggestions are returned again.
  EXPECT_FALSE(GetSuggestionsForProfiles(form, form.fields()[0].global_id(),
                                         {NAME_FIRST, NAME_LAST})
                   .empty());
}
#endif

// Tests that we return address profile suggestions values even when some fields
// are already autofilled, and that suggestions ignore the autofilled fields and
// deduplicate accordingly.
TEST_F(AddressSuggestionGeneratorTest, AlreadyAutofilledMergeValues) {
  // Set up the profiles.
  // Two profiles have the same last name, and the third shares the same first
  // letter for last name.
  AutofillProfile profile1(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile1.set_guid(MakeGuid(103));
  profile1.usage_history().set_use_date(base::Time::Now() - base::Days(2));
  profile1.SetInfo(NAME_FIRST, u"Robin",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(NAME_LAST, u"Grimes",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(ADDRESS_HOME_LINE1, u"1234 Smith Blvd.",
                   base::i18n::GetKnownLanguageTag("en-US"));
  address_data().AddProfile(profile1);

  AutofillProfile profile2(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile2.set_guid(MakeGuid(124));
  profile2.usage_history().set_use_date(base::Time::Now() - base::Days(1));
  profile2.SetInfo(NAME_FIRST, u"Carl",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(NAME_LAST, u"Grimes",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(ADDRESS_HOME_LINE1, u"1234 Smith Blvd.",
                   base::i18n::GetKnownLanguageTag("en-US"));
  address_data().AddProfile(profile2);

  AutofillProfile profile3(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile3.set_guid(MakeGuid(126));
  profile3.usage_history().set_use_date(base::Time::Now());
  profile3.SetInfo(NAME_FIRST, u"Aaron",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile3.SetInfo(NAME_LAST, u"Googler",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile3.SetInfo(ADDRESS_HOME_LINE1, u"1600 Amphitheater pkwy",
                   base::i18n::GetKnownLanguageTag("en-US"));
  address_data().AddProfile(profile3);

  // Create a form with three fields: NAME_FIRST, NAME_LAST, ADDRESS_HOME_LINE1.
  FormData form = test::GetFormData({.fields = {{.role = NAME_FIRST},
                                                {.role = NAME_LAST},
                                                {.role = ADDRESS_HOME_LINE1}}});

  // Field 0 (NAME_FIRST) is already autofilled with value "John".
  test_api(form).field(0).set_value(u"John");
  test_api(form).field(0).set_is_autofilled_according_to_renderer(true);

  std::unique_ptr<FormStructure> form_structure =
      std::make_unique<FormStructure>(form);
  test_api(*form_structure)
      .SetFieldTypes({NAME_FIRST, NAME_LAST, ADDRESS_HOME_LINE1});
  form_structure->field(0)->AddFieldModifier(FieldModifier::kAutofill);

  AddressSuggestionGenerator generator(
      mojom::AutofillSuggestionTriggerSource::kFormControlElementClicked);

  std::vector<Suggestion> suggestions;
  generator.GenerateSuggestions(
      form, form.fields()[1], form_structure.get(), form_structure->field(1),
      *autofill_client(),
      [&](SuggestionGenerator::ReturnedSuggestions returned_suggestions) {
        suggestions = std::move(returned_suggestions.second);
      });

  // Since field 0 is already autofilled, NAME_FIRST is ignored during
  // deduplication. Thus Robin Grimes and Carl Grimes are deduplicated into a
  // single suggestion.
  EXPECT_THAT(
      suggestions,
      testing::ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressEntry, u"Googler",
                           Suggestion::Icon::kAccount,
                           {{Suggestion::Text(u"1600 Amphitheater pkwy")}}),
          EqualsSuggestion(SuggestionType::kAddressEntry, u"Grimes",
                           Suggestion::Icon::kAccount,
                           {{Suggestion::Text(u"1234 Smith Blvd.")}}),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsManageAddressesSuggestion()));
}

// Tests that we return email profile suggestions when the field is classified
// as an email address (even when it has an autocomplete="username" attribute).
TEST_F(AddressSuggestionGeneratorTest, ForEmailFieldWithUserNameAutocomplete) {
  // Set up a profile with full name and email address
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetRawInfo(NAME_FULL, u"Natty Bumppo");
  profile.SetRawInfo(EMAIL_ADDRESS, u"test@example.com");
  address_data().AddProfile(profile);

  // Create a form with two fields: NAME_FIRST and EMAIL_ADDRESS
  const FormData form =
      test::GetFormData({.fields = {{.name = u"firstname"},
                                    {
                                        .name = u"email",
                                        .max_length = 30,
                                        .autocomplete_attribute = "username",
                                    }}});

  std::vector<Suggestion> address_suggestions = GetSuggestionsForProfiles(
      form, form.fields()[1].global_id(), {NAME_FIRST, EMAIL_ADDRESS});

  // Verify that suggestions contain the email as main text, kEmail icon, and
  // full name as label
  EXPECT_THAT(
      address_suggestions,
      testing::ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressEntry, u"test@example.com",
                           Suggestion::Icon::kEmail,
                           {{Suggestion::Text(u"Natty Bumppo")}}),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsManageAddressesSuggestion()));
}

// Test that we return all address profile suggestions when all form fields
// are empty.
TEST_F(AddressSuggestionGeneratorTest, EmptyValue) {
  // Setup two different test profiles.
  AutofillProfile p1 = test::GetFullProfile();
  AutofillProfile p2 = test::GetFullProfile2();

  // Force John to have a higher ranking score so he is ordered first
  p1.usage_history().set_use_count(10);
  p1.usage_history().set_use_date(base::Time::Now());
  p2.usage_history().set_use_count(5);
  p2.usage_history().set_use_date(base::Time::Now() - base::Days(1));

  address_data().AddProfile(p1);
  address_data().AddProfile(p2);

  FormFieldData triggering_field;

  // Retrieve address suggestions from the generator
  std::vector<Suggestion> address_suggestions =
      GetSuggestionsForProfiles(triggering_field, NAME_FIRST);

  // Verify that suggestions match profiles `p1`, `p2`, and the footer
  EXPECT_THAT(
      address_suggestions,
      testing::ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntry,
                                            p1.GetRawInfo(NAME_FIRST)),
                           EqualsSuggestion(SuggestionType::kAddressEntry,
                                            p2.GetRawInfo(NAME_FIRST)),
                           EqualsSuggestion(SuggestionType::kSeparator),
                           EqualsManageAddressesSuggestion()));
}

// Tests that suggestions are suppressed for autocomplete="unrecognized" fields
// on desktop, but are unconditionally allowed on mobile platforms.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
TEST_F(AddressSuggestionGeneratorTest, AutocompleteUnrecognized) {
  AutofillProfile profile = test::GetFullProfile();
  address_data().AddProfile(profile);
  // Create a field with autocomplete="unrecognized"
  FormFieldData triggering_field;
  triggering_field.set_autocomplete_attribute("unrecognized");
  std::vector<Suggestion> address_suggestions =
      GetSuggestionsForProfiles(triggering_field, NAME_FIRST);
  EXPECT_FALSE(address_suggestions.empty());
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

// Test that we return only matching address profile suggestions when the
// selected form field has been partially filled out.
TEST_F(AddressSuggestionGeneratorTest, MatchCharacter) {
  // Setup two different test profiles.
  AutofillProfile p1 = test::GetFullProfile();
  AutofillProfile p2 = test::GetFullCanadianProfile();
  address_data().AddProfile(p1);
  address_data().AddProfile(p2);
  // Create a triggering field partially filled out with "J"
  FormFieldData triggering_field;
  triggering_field.set_value(u"J");
  // Retrieve address suggestions from the generator
  std::vector<Suggestion> address_suggestions =
      GetSuggestionsForProfiles(triggering_field, NAME_FIRST);
  // Verify that only profile `p1` and the footer are returned
  EXPECT_THAT(
      address_suggestions,
      testing::ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntry,
                                            p1.GetRawInfo(NAME_FIRST)),
                           EqualsSuggestion(SuggestionType::kSeparator),
                           EqualsManageAddressesSuggestion()));
}

// Tests that when focusing on an autofilled field, the user gets
// field-by-field filling suggestions without prefix matching.
TEST_F(AddressSuggestionGeneratorTest, FieldSwapping) {
  AutofillProfile p1 = test::GetFullProfile();
  address_data().AddProfile(p1);
  // Create a form with a field that was already autofilled.
  const FormData form = test::GetFormData(
      {.fields = {{.value = u"Full Name",
                   .autocomplete_attribute = "name",
                   .is_autofilled_according_to_renderer = true}}});
  FormStructure form_structure(form);
  AutofillField& trigger_field = *form_structure.field(0);
  trigger_field.AddFieldModifier(FieldModifier::kAutofill);
  trigger_field.set_filling_product(FillingProduct::kAddress);

  std::vector<Suggestion> address_suggestions = GetSuggestionsForProfiles(
      form_structure, trigger_field.global_id(), {NAME_FULL});
  // Verify that we get field-by-field filling suggestions, separator,
  // UndoOrClear and Manage
  EXPECT_THAT(address_suggestions,
              testing::ElementsAre(
                  EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                                   p1.GetRawInfo(NAME_FULL)),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kUndo),
                  EqualsManageAddressesSuggestion()));
}

// Tests that when focusing an already autofilled field, the generated
// field-by-field filling suggestions have no label descriptions.
TEST_F(AddressSuggestionGeneratorTest, AlreadyAutofilledNoLabels) {
  // Setup profiles with different name initials.
  AutofillProfile p1 = test::GetFullProfile();
  AutofillProfile p2 = test::GetFullCanadianProfile();
  address_data().AddProfile(p1);
  address_data().AddProfile(p2);
  // First name is already autofilled
  const FormData form = test::GetFormData(
      {.fields = {
           {.value = u"J", .is_autofilled_according_to_renderer = true}}});
  FormStructure form_structure(form);
  AutofillField& trigger_field = *form_structure.field(0);
  trigger_field.AddFieldModifier(FieldModifier::kAutofill);
  trigger_field.set_filling_product(FillingProduct::kAddress);

  std::vector<Suggestion> address_suggestions = GetSuggestionsForProfiles(
      form_structure, trigger_field.global_id(), {NAME_FIRST});
  EXPECT_THAT(
      address_suggestions,
      testing::ElementsAre(
          AllOf(EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                                 p2.GetRawInfo(NAME_FIRST),
                                 Suggestion::Icon::kAccount),
                Field(&Suggestion::labels, testing::IsEmpty())),
          AllOf(EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                                 p1.GetRawInfo(NAME_FIRST),
                                 Suggestion::Icon::kAccount),
                Field(&Suggestion::labels, testing::IsEmpty())),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kUndo),
          EqualsManageAddressesSuggestion()));
}

// Tests that address suggestions are not generated when contact info is blocked
// by the AutofillSettings policy.
TEST_F(AddressSuggestionGeneratorTest, AutofillSettingsBlocked) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);

  AutofillProfile p1 = test::GetFullProfile();
  address_data().AddProfile(p1);

  autofill_client()->SetAutofillTypeBlockedByPolicy(
      AutofillClient::AutofillPolicyDataCategory::kContactInfo, true);

  FormFieldData triggering_field;
  std::vector<Suggestion> suggestions =
      GetSuggestionsForProfiles(triggering_field, NAME_FIRST);
  EXPECT_TRUE(suggestions.empty());

  // Verify that turning off the policy restores suggestions.
  autofill_client()->SetAutofillTypeBlockedByPolicy(
      AutofillClient::AutofillPolicyDataCategory::kContactInfo, false);
  EXPECT_FALSE(GetSuggestionsForProfiles(triggering_field, NAME_FIRST).empty());
}

}  // namespace
}  // namespace autofill
