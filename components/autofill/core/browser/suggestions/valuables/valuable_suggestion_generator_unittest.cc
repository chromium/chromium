// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/suggestions/valuables/valuable_suggestion_generator.h"

#include <string_view>
#include <variant>
#include <vector>

#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_manager/valuables/test_valuables_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager_test_api.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_test_helpers.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {

namespace {

using testing::Field;
using testing::Matcher;

url::Origin MakeOrigin(std::string_view url) {
  return url::Origin::Create(GURL(url));
}

// Custom matcher to verify the icon image expectations.
MATCHER_P2(SuggestionIconHasImageOrUrl, expected_image, expected_url, "") {
  if constexpr (BUILDFLAG(IS_ANDROID)) {
    auto* custom_icon_url =
        std::get_if<Suggestion::CustomIconUrl>(&arg.custom_icon);
    GURL url = custom_icon_url ? **custom_icon_url : GURL();
    return url == expected_url;
  } else {
    CHECK(std::holds_alternative<gfx::Image>(arg.custom_icon));
    return gfx::test::AreImagesEqual(std::get<gfx::Image>(arg.custom_icon),
                                     expected_image);
  }
}

Matcher<Suggestion> EqualsLoyaltyCardSuggestion(
    const std::u16string& number,
    const std::u16string& merchant_name,
    const std::string& id) {
  return EqualsSuggestion(
      SuggestionType::kLoyaltyCardEntry, number,
      /*is_main_text_primary=*/true, Suggestion::Icon::kNoIcon,
      {{Suggestion::Text(merchant_name)}}, Suggestion::Guid(id));
}

#if !BUILDFLAG(IS_ANDROID)
Matcher<Suggestion> EqualsLoyaltyCardSuggestion(
    const std::u16string& number,
    const std::u16string& merchant_name,
    const std::string& id,
    Suggestion::LetterMonochromeIcon letter_icon) {
  return AllOf(EqualsLoyaltyCardSuggestion(number, merchant_name, id),
               Field(&Suggestion::custom_icon, letter_icon));
}
#endif  // !BUILDFLAG(IS_ANDROID)

Matcher<Suggestion> EqualsManageLoyaltyCardsSuggestion() {
  return EqualsSuggestion(
      SuggestionType::kManageLoyaltyCard,
      l10n_util::GetStringUTF16(IDS_AUTOFILL_MANAGE_LOYALTY_CARDS),
      Suggestion::Icon::kSettings);
}

class MockAutofillClient : public TestAutofillClient {
 public:
  MOCK_METHOD(ValuablesDataManager*, GetValuablesDataManager, (), (override));
};

class ValuableSuggestionGeneratorTest : public testing::Test {
 public:
  ValuableSuggestionGeneratorTest() {
    const std::vector<LoyaltyCard> loyalty_cards = {
        LoyaltyCard(
            /*loyalty_card_id=*/ValuableId("loyalty_card_id_1"),
            /*merchant_name=*/"CVS Pharmacy",
            /*program_name=*/"CVS Extra",
            /*program_logo=*/GURL("https://empty.url.com"),
            /*loyalty_card_number=*/"987654321987654321",
            /*merchant_domains=*/
            {GURL("https://domain1.example"),
             GURL("https://common-domain.example")},
            /*use_date=*/{}, /*use_count=*/0),
        LoyaltyCard(/*loyalty_card_id=*/ValuableId("loyalty_card_id_3"),
                    /*merchant_name=*/"Walgreens",
                    /*program_name=*/"CustomerCard",
                    /*program_logo=*/GURL("https://empty.url.com"),
                    /*loyalty_card_number=*/"998766823",
                    /*merchant_domains=*/
                    {GURL("https://domain2.example"),
                     GURL("https://common-domain.example")},
                    /*use_date=*/{}, /*use_count=*/0),
        LoyaltyCard(/*loyalty_card_id=*/ValuableId("loyalty_card_id_2"),
                    /*merchant_name=*/"Ticket Maester",
                    /*program_name=*/"TourLoyal",
                    /*program_logo=*/GURL("https://empty.url.com"),
                    /*loyalty_card_number=*/"37262999281",
                    /*merchant_domains=*/
                    {GURL("https://domain2.example"),
                     GURL("https://common-domain.example")},
                    /*use_date=*/{}, /*use_count=*/0)};
    test_api(valuables_data_manager()).SetLoyaltyCards(loyalty_cards);
    ON_CALL(autofill_client_, GetValuablesDataManager())
        .WillByDefault(testing::Return(&valuables_data_manager_));
    form_structure_ =
        std::make_unique<FormStructure>(test::CreateTestLoyaltyCardFormData());
    test_api(*form_structure_).SetFieldTypes({LOYALTY_MEMBERSHIP_ID});
  }

  void set_last_committed_primary_main_frame_url(const GURL& url) {
    test_autofill_client().set_last_committed_primary_main_frame_url(url);
    if (form_structure_) {
      for (const auto& field : form_structure_->fields()) {
        field->set_origin(url::Origin::Create(url));
      }
    }
  }

  TestAutofillClient& test_autofill_client() { return autofill_client_; }
  AutofillClient& client() { return autofill_client_; }
  FormStructure& form() { return *form_structure_; }
  AutofillField& field() { return *form_structure_->fields().front(); }
  FormFieldData& field_data() { return *form_structure_->fields().front(); }
  gfx::Image CustomIconForTest() { return gfx::test::CreateImage(32, 32); }

  TestValuablesDataManager& valuables_data_manager() {
    return valuables_data_manager_;
  }

 private:
  TestValuablesDataManager valuables_data_manager_;
  base::test::SingleThreadTaskEnvironment task_environment_;
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  MockAutofillClient autofill_client_;
  std::unique_ptr<FormStructure> form_structure_;
};


TEST_F(ValuableSuggestionGeneratorTest, WithMatchingDomain) {
  set_last_committed_primary_main_frame_url(
      GURL("https://domain2.example/test"));
  std::vector<Suggestion> suggestions_with_matching_domain =
      GetSuggestionsForLoyaltyCards(form().ToFormData(), &form(), field(),
                                    &field(), PasswordFormClassification(),
                                    client());
  EXPECT_THAT(
      suggestions_with_matching_domain,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3"),
#if !BUILDFLAG(IS_ANDROID)
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(
              SuggestionType::kAllLoyaltyCardsEntry,
              l10n_util::GetStringUTF16(
                  IDS_AUTOFILL_LOYALTY_CARDS_ALL_YOUR_CARDS_SUBMENU_TITLE)),
#endif  // !BUILDFLAG(IS_ANDROID)
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsManageLoyaltyCardsSuggestion()));

#if !BUILDFLAG(IS_ANDROID)
  const Suggestion& lc_submenu_suggestion = suggestions_with_matching_domain[3];
  EXPECT_EQ(lc_submenu_suggestion.acceptability,
            Suggestion::Acceptability::kSelectableButUnacceptable);
  EXPECT_THAT(
      lc_submenu_suggestion.children,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1"),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3")));
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(ValuableSuggestionGeneratorTest, WithMatchingDomainAndFieldAutofilled) {
  set_last_committed_primary_main_frame_url(
      GURL("https://domain2.example/test"));
  field().AddFieldModifier(FieldModifier::kAutofill);
  field().set_filling_product(FillingProduct::kLoyaltyCard);
  std::vector<Suggestion> suggestions_with_matching_domain =
      GetSuggestionsForLoyaltyCards(form().ToFormData(), &form(), field(),
                                    &field(), PasswordFormClassification(),
                                    client());
  EXPECT_THAT(
      suggestions_with_matching_domain,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3"),
#if !BUILDFLAG(IS_ANDROID)
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(
              SuggestionType::kAllLoyaltyCardsEntry,
              l10n_util::GetStringUTF16(
                  IDS_AUTOFILL_LOYALTY_CARDS_ALL_YOUR_CARDS_SUBMENU_TITLE)),
#endif  // !BUILDFLAG(IS_ANDROID)
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kUndo),
          EqualsManageLoyaltyCardsSuggestion()));

#if !BUILDFLAG(IS_ANDROID)
  const Suggestion& lc_submenu_suggestion = suggestions_with_matching_domain[3];
  EXPECT_EQ(lc_submenu_suggestion.acceptability,
            Suggestion::Acceptability::kSelectableButUnacceptable);
  EXPECT_THAT(
      lc_submenu_suggestion.children,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1"),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3")));
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(ValuableSuggestionGeneratorTest, AllMatchDomain) {
  set_last_committed_primary_main_frame_url(
      GURL("https://common-domain.example/test"));
  EXPECT_THAT(
      GetSuggestionsForLoyaltyCards(form().ToFormData(), &form(), field(),
                                    &field(), PasswordFormClassification(),
                                    client()),
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1"),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsManageLoyaltyCardsSuggestion()));
}

TEST_F(ValuableSuggestionGeneratorTest, SuggestionsCustomIcon) {
  test_api(valuables_data_manager()).ClearLoyaltyCards();
  const GURL program_logo = GURL("https://empty.url.com");
  gfx::Image fake_image = CustomIconForTest();
  test_api(valuables_data_manager())
      .AddLoyaltyCard(LoyaltyCard(
          /*loyalty_card_id=*/ValuableId("loyalty_card_id_1"),
          /*merchant_name=*/"CVS Pharmacy",
          /*program_name=*/"CVS Extra",
          /*program_logo=*/program_logo,
          /*loyalty_card_number=*/"987654321987654321",
          {GURL("https://domain1.example")},
          /*use_date=*/{}, /*use_count=*/0));
  valuables_data_manager().CacheImage(program_logo, fake_image);
  test_api(valuables_data_manager()).NotifyObservers();
  set_last_committed_primary_main_frame_url(
      GURL("https://domain1.example/test"));

  std::vector<Suggestion> suggestions = GetSuggestionsForLoyaltyCards(
      form().ToFormData(), &form(), field(), &field(),
      PasswordFormClassification(), client());
  EXPECT_THAT(suggestions,
              testing::ElementsAre(EqualsLoyaltyCardSuggestion(
                                       u"987654321987654321", u"CVS Pharmacy",
                                       "loyalty_card_id_1"),
                                   EqualsSuggestion(SuggestionType::kSeparator),
                                   EqualsManageLoyaltyCardsSuggestion()));
  // Verify that for loyalty cards, the custom icon is shown.
  EXPECT_THAT(suggestions[0],
              SuggestionIconHasImageOrUrl(fake_image, program_logo));
}

TEST_F(ValuableSuggestionGeneratorTest,
       CreateLoyaltyCardSuggestionsForMergeDeprecated_ExistingLoyaltyCards) {
  const std::vector<LoyaltyCard> loyalty_cards = {
      LoyaltyCard(
          /*loyalty_card_id=*/ValuableId("loyalty_card_id_1"),
          /*merchant_name=*/"CVS Pharmacy",
          /*program_name=*/"CVS Extra",
          /*program_logo=*/GURL("https://empty.url.com"),
          /*loyalty_card_number=*/"987654321987654321",
          {GURL("https://domain1.example"),
           GURL("https://common-matching-domain.example")},
          /*use_date=*/{}, /*use_count=*/0),
      LoyaltyCard(/*loyalty_card_id=*/ValuableId("loyalty_card_id_2"),
                  /*merchant_name=*/"Ticket Maester",
                  /*program_name=*/"TourLoyal",
                  /*program_logo=*/GURL("https://empty.url.com"),
                  /*loyalty_card_number=*/"37262999281",
                  {GURL("https://domain2.example"),
                   GURL("https://common-matching-domain.example")},
                  /*use_date=*/{}, /*use_count=*/0),
      LoyaltyCard(/*loyalty_card_id=*/ValuableId("loyalty_card_id_3"),
                  /*merchant_name=*/"Walgreens",
                  /*program_name=*/"CustomerCard",
                  /*program_logo=*/GURL("https://empty.url.com"),
                  /*loyalty_card_number=*/"998766823",
                  {GURL("https://domain2.example"),
                   GURL("https://common-domain.example")},
                  /*use_date=*/{}, /*use_count=*/0)};
  test_api(valuables_data_manager()).SetLoyaltyCards(loyalty_cards);

  const url::Origin main_frame_origin =
      MakeOrigin("https://common-matching-domain.example/test");
  std::vector<Suggestion> loyalty_card_suggestions =
      CreateLoyaltyCardSuggestionsForMergeDeprecated(
          valuables_data_manager(), main_frame_origin, main_frame_origin);

#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(
      loyalty_card_suggestions,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1"),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2")));
#else
  ASSERT_THAT(loyalty_card_suggestions,
              testing::ElementsAre(EqualsSuggestion(
                  SuggestionType::kAllLoyaltyCardsEntry,
                  l10n_util::GetStringUTF16(
                      IDS_AUTOFILL_LOYALTY_CARDS_SUBMENU_TITLE))));
  const Suggestion& lc_submenu_suggestion = loyalty_card_suggestions[0];
  EXPECT_EQ(lc_submenu_suggestion.acceptability,
            Suggestion::Acceptability::kSelectableButUnacceptable);
  EXPECT_THAT(
      lc_submenu_suggestion.children,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1",
                                      Suggestion::LetterMonochromeIcon(u"C")),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2",
                                      Suggestion::LetterMonochromeIcon(u"T")),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsManageLoyaltyCardsSuggestion()));
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_THAT(lc_submenu_suggestion,
              HasIcon(Suggestion::Icon::kGoogleWalletMonochrome));
#endif
#endif  // BUILDFLAG(IS_ANDROID)
}

TEST_F(ValuableSuggestionGeneratorTest,
       CreateLoyaltyCardSuggestionsForMergeDeprecated_NoLoyaltyCards) {
  test_api(valuables_data_manager()).SetLoyaltyCards({});

  const url::Origin main_frame_origin =
      MakeOrigin("https://common-domain.example/test");
  EXPECT_THAT(
      CreateLoyaltyCardSuggestionsForMergeDeprecated(
          valuables_data_manager(), main_frame_origin, main_frame_origin),
      testing::IsEmpty());
}

TEST_F(ValuableSuggestionGeneratorTest,
       CreateLoyaltyCardSuggestionsForMergeDeprecated_OriginMismatch) {
  const std::vector<LoyaltyCard> loyalty_cards = {LoyaltyCard(
      /*loyalty_card_id=*/ValuableId("loyalty_card_id_1"),
      /*merchant_name=*/"CVS Pharmacy",
      /*program_name=*/"CVS Extra",
      /*program_logo=*/GURL("https://empty.url.com"),
      /*loyalty_card_number=*/"987654321987654321",
      {GURL("https://domain1.example"),
       GURL("https://common-matching-domain.example")},
      /*use_date=*/{}, /*use_count=*/0)};
  test_api(valuables_data_manager()).SetLoyaltyCards(loyalty_cards);

  std::vector<Suggestion> loyalty_card_suggestions =
      CreateLoyaltyCardSuggestionsForMergeDeprecated(
          valuables_data_manager(),
          MakeOrigin("https://common-matching-domain.example/test"),
          MakeOrigin("https://cross-origin.example"));
  EXPECT_TRUE(loyalty_card_suggestions.empty());
}

// TODO(crbug.com/431155933): Remove this test when cleaning up the feature.
// The test is subsumed by GetSuggestionsForLoyaltyCards_SuggestionsUpdatedIPH
// right below, whose name should be updated when cleaning up the feature.
TEST_F(ValuableSuggestionGeneratorTest, SuggestionsIPH) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kAutofillAiWalletVehicleRegistration,
                             features::kAutofillAiWalletFlightReservation});
  test_api(valuables_data_manager()).ClearLoyaltyCards();
  test_api(valuables_data_manager())
      .AddLoyaltyCard(LoyaltyCard(
          /*loyalty_card_id=*/ValuableId("loyalty_card_id_1"),
          /*merchant_name=*/"CVS Pharmacy",
          /*program_name=*/"CVS Extra",
          /*program_logo=*/GURL("https://empty.url.com"),
          /*loyalty_card_number=*/"987654321987654321",
          {GURL("https://domain1.example")},
          /*use_date=*/{}, /*use_count=*/0));

  raw_ptr<const base::Feature> kIphFeature =
      &feature_engagement::kIPHAutofillEnableLoyaltyCardsFeature;
  set_last_committed_primary_main_frame_url(
      GURL("https://domain1.example/test"));
  EXPECT_THAT(GetSuggestionsForLoyaltyCards(
                  form().ToFormData(), &form(), field(), &field(),
                  PasswordFormClassification(), client()),
              testing::ElementsAre(HasIphFeature(kIphFeature),
                                   HasNoIphFeature(), HasNoIphFeature()));
}

TEST_F(ValuableSuggestionGeneratorTest, SuggestionsUpdatedIPH) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiWalletVehicleRegistration,
                            features::kAutofillAiWalletFlightReservation},
      /*disabled_features=*/{});
  test_api(valuables_data_manager()).ClearLoyaltyCards();
  test_api(valuables_data_manager())
      .AddLoyaltyCard(LoyaltyCard(
          /*loyalty_card_id=*/ValuableId("loyalty_card_id_1"),
          /*merchant_name=*/"CVS Pharmacy",
          /*program_name=*/"CVS Extra",
          /*program_logo=*/GURL("https://empty.url.com"),
          /*loyalty_card_number=*/"987654321987654321",
          {GURL("https://domain1.example")},
          /*use_date=*/{}, /*use_count=*/0));

  raw_ptr<const base::Feature> kIphFeature =
      &feature_engagement::kIPHAutofillAiValuablesFeature;
  set_last_committed_primary_main_frame_url(
      GURL("https://domain1.example/test"));
  EXPECT_THAT(GetSuggestionsForLoyaltyCards(
                  form().ToFormData(), &form(), field(), &field(),
                  PasswordFormClassification(), client()),
              testing::ElementsAre(HasIphFeature(kIphFeature),
                                   HasNoIphFeature(), HasNoIphFeature()));
}

// Checks that all loyalty cards are returned as suggestion data, and
// used for generating suggestions.
TEST_F(ValuableSuggestionGeneratorTest, GeneratesLoyaltyCardSuggestions) {
  set_last_committed_primary_main_frame_url(
      GURL("https://common-domain.example/test"));

  base::MockCallback<
      base::OnceCallback<void(SuggestionGenerator::ReturnedSuggestions)>>
      suggestions_generated_callback;

  LoyaltyCardSuggestionGenerator generator((PasswordFormClassification()));

  EXPECT_CALL(
      suggestions_generated_callback,
      Run(testing::Pair(
          SuggestionGenerator::SuggestionDataSource::kLoyaltyCard,
          UnorderedElementsAre(
              EqualsLoyaltyCardSuggestion(u"987654321987654321",
                                          u"CVS Pharmacy", "loyalty_card_id_1"),
              EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                          "loyalty_card_id_2"),
              EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                          "loyalty_card_id_3"),
              EqualsSuggestion(SuggestionType::kSeparator),
              EqualsManageLoyaltyCardsSuggestion()))));
  generator.GenerateSuggestions(form().ToFormData(), field(), &form(), &field(),
                                test_autofill_client(),
                                suggestions_generated_callback.Get());
}

TEST_F(ValuableSuggestionGeneratorTest, NoMatchingDomain_NoPasswordForm) {
  set_last_committed_primary_main_frame_url(
      GURL("https://not-existing-domain.example/test"));
  std::vector<Suggestion> suggestions = GetSuggestionsForLoyaltyCards(
      form().ToFormData(), &form(), field(), &field(),
      PasswordFormClassification{
          .type = PasswordFormClassification::Type::kNoPasswordForm},
      client());
#if !BUILDFLAG(IS_ANDROID)
  ASSERT_FALSE(suggestions.empty());
  const Suggestion& lc_submenu_suggestion = suggestions[0];
  EXPECT_EQ(lc_submenu_suggestion.acceptability,
            Suggestion::Acceptability::kSelectableButUnacceptable);
  EXPECT_THAT(
      lc_submenu_suggestion.children,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1"),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3")));
  EXPECT_THAT(suggestions[1], EqualsSuggestion(SuggestionType::kSeparator));
  EXPECT_THAT(suggestions[2], EqualsManageLoyaltyCardsSuggestion());
#else  // !BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(suggestions, testing::ElementsAre(EqualsSuggestion(
                               SuggestionType::kAllLoyaltyCardsEntry)));
#endif
}

TEST_F(ValuableSuggestionGeneratorTest, WithMatchingDomain_OnPasswordForm) {
  set_last_committed_primary_main_frame_url(
      GURL("https://domain2.example/test"));
  std::vector<Suggestion> suggestions_with_matching_domain =
      GetSuggestionsForLoyaltyCards(
          form().ToFormData(), &form(), field(), &field(),
          PasswordFormClassification{
              .type = PasswordFormClassification::Type::kLoginForm},
          client());

#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(suggestions_with_matching_domain,
              testing::ElementsAre(
                  EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                              "loyalty_card_id_2"),
                  EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                              "loyalty_card_id_3"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsManageLoyaltyCardsSuggestion()));
#else  // BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(
      suggestions_with_matching_domain,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(
              SuggestionType::kAllLoyaltyCardsEntry,
              l10n_util::GetStringUTF16(
                  IDS_AUTOFILL_LOYALTY_CARDS_ALL_YOUR_CARDS_SUBMENU_TITLE)),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsManageLoyaltyCardsSuggestion()));

  const Suggestion& lc_submenu_suggestion = suggestions_with_matching_domain[3];
  EXPECT_EQ(lc_submenu_suggestion.acceptability,
            Suggestion::Acceptability::kSelectableButUnacceptable);
  EXPECT_THAT(
      lc_submenu_suggestion.children,
      testing::ElementsAre(
          EqualsLoyaltyCardSuggestion(u"987654321987654321", u"CVS Pharmacy",
                                      "loyalty_card_id_1"),
          EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                      "loyalty_card_id_2"),
          EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                      "loyalty_card_id_3")));
#endif
}

TEST_F(ValuableSuggestionGeneratorTest, NoMatchingDomain_OnPasswordForm) {
  set_last_committed_primary_main_frame_url(
      GURL("https://not-existing-domain.example/test"));
  EXPECT_THAT(GetSuggestionsForLoyaltyCards(
                  form().ToFormData(), &form(), field(), &field(),
                  PasswordFormClassification{
                      .type = PasswordFormClassification::Type::kLoginForm},
                  client()),
              testing::IsEmpty());
}

// Tests that no loyalty card suggestions are shown when no data is available.
TEST_F(ValuableSuggestionGeneratorTest, LoyaltyCardsEmpty) {
  TestAutofillClient client;
  EXPECT_THAT(GetSuggestionsForLoyaltyCards(
                  form().ToFormData(), &form(), field(), &field(),
                  PasswordFormClassification(), client),
              testing::IsEmpty());
}

// Tests that `CreateLoyaltyCardSuggestionsForMerge` filters standalone loyalty
// card suggestions down to top-level affiliated entries (dropping the "All your
// loyalty cards" submenu, undo, and top-level manage footer) and wraps them in
// the "Loyalty cards" submenu on Desktop.
TEST_F(ValuableSuggestionGeneratorTest,
       CreateLoyaltyCardSuggestionsForMerge_FiltersStandaloneSuggestions) {
  set_last_committed_primary_main_frame_url(
      GURL("https://domain2.example/test"));
  field().AddFieldModifier(FieldModifier::kAutofill);
  field().set_filling_product(FillingProduct::kLoyaltyCard);

  std::vector<Suggestion> standalone_suggestions =
      GetSuggestionsForLoyaltyCards(form().ToFormData(), &form(), field(),
                                    &field(), PasswordFormClassification(),
                                    client());
  std::vector<Suggestion> merged_suggestions =
      CreateLoyaltyCardSuggestionsForMerge(std::move(standalone_suggestions));

#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(merged_suggestions,
              testing::ElementsAre(
                  EqualsLoyaltyCardSuggestion(u"37262999281", u"Ticket Maester",
                                              "loyalty_card_id_2"),
                  EqualsLoyaltyCardSuggestion(u"998766823", u"Walgreens",
                                              "loyalty_card_id_3")));
#else
  ASSERT_THAT(merged_suggestions,
              testing::ElementsAre(EqualsSuggestion(
                  SuggestionType::kAllLoyaltyCardsEntry,
                  l10n_util::GetStringUTF16(
                      IDS_AUTOFILL_LOYALTY_CARDS_SUBMENU_TITLE))));
  const Suggestion& lc_submenu_suggestion = merged_suggestions[0];
  EXPECT_EQ(lc_submenu_suggestion.acceptability,
            Suggestion::Acceptability::kSelectableButUnacceptable);
  EXPECT_THAT(lc_submenu_suggestion.children,
              testing::ElementsAre(
                  EqualsLoyaltyCardSuggestion(
                      u"37262999281", u"Ticket Maester", "loyalty_card_id_2",
                      Suggestion::LetterMonochromeIcon(u"T")),
                  EqualsLoyaltyCardSuggestion(
                      u"998766823", u"Walgreens", "loyalty_card_id_3",
                      Suggestion::LetterMonochromeIcon(u"W")),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsManageLoyaltyCardsSuggestion()));
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_THAT(lc_submenu_suggestion,
              HasIcon(Suggestion::Icon::kGoogleWalletMonochrome));
#endif
#endif  // BUILDFLAG(IS_ANDROID)
}

// Tests that `CreateLoyaltyCardSuggestionsForMerge` returns an empty list when
// standalone suggestions only contain non-affiliated cards.
TEST_F(ValuableSuggestionGeneratorTest,
       CreateLoyaltyCardSuggestionsForMerge_OnlyNonAffiliatedCards) {
  set_last_committed_primary_main_frame_url(
      GURL("https://not-existing-domain.example/test"));

  std::vector<Suggestion> standalone_suggestions =
      GetSuggestionsForLoyaltyCards(
          form().ToFormData(), &form(), field(), &field(),
          PasswordFormClassification{
              .type = PasswordFormClassification::Type::kNoPasswordForm},
          client());
  ASSERT_FALSE(standalone_suggestions.empty());

  EXPECT_THAT(
      CreateLoyaltyCardSuggestionsForMerge(std::move(standalone_suggestions)),
      testing::IsEmpty());
}

}  // namespace
}  // namespace autofill
