// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_keyboard_accessory_controller_impl.h"

#include <string>

#include "base/i18n/rtl.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/autofill/ui/ui_util.h"
#include "chrome/browser/ui/android/autofill/test_autofill_keyboard_accessory_controller_autofill_client.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller_test_base.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_test_api.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_labels.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/pointer/pointer_device.h"
#include "url/gurl.h"

namespace autofill {
namespace {

using ::base::Bucket;
using ::base::BucketsAre;
using base::test::RunOnceCallback;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::Mock;
using ::testing::MockFunction;
using ::testing::Property;
using ::testing::Return;

using RemovalConfirmationText =
    AutofillKeyboardAccessoryController::RemovalConfirmationText;
using GmailSourceMetadata =
    EntityInstance::PersonalContextRecordTypePayload::GmailSourceMetadata;
using PhotosSourceMetadata =
    EntityInstance::PersonalContextRecordTypePayload::PhotosSourceMetadata;
using Source = EntityInstance::PersonalContextRecordTypePayload::Source;

auto MatchesConfirmationText(const std::u16string& title,
                             const std::u16string& body,
                             const std::u16string& confirm_button_text,
                             bool is_body_link_empty) {
  return AllOf(
      Field("title", &RemovalConfirmationText::title, title),
      Field("body", &RemovalConfirmationText::body, body),
      Field("confirm_button_text",
            &RemovalConfirmationText::confirm_button_text, confirm_button_text),
      Field("body_link", &RemovalConfirmationText::body_link,
            Property(&std::u16string::empty, is_body_link_empty)));
}

std::vector<Suggestion> CreateSuggestionsWithUndoOrClearEntry(
    size_t clear_form_offset) {
  auto create_pw_suggestion = [](std::u16string_view password,
                                 std::u16string_view username,
                                 std::u16string_view origin) {
    Suggestion s(/*main_text=*/std::u16string(username),
                 /*label=*/std::u16string(password), Suggestion::Icon::kNoIcon,
                 SuggestionType::kPasswordEntry);
    s.additional_label = std::u16string(origin);
    return s;
  };
  std::vector<Suggestion> suggestions = {
      create_pw_suggestion(u"****************", u"Alf", u""),
      create_pw_suggestion(u"****************", u"Berta", u"psl.origin.eg"),
      create_pw_suggestion(u"***", u"Carl", u"")};
  suggestions.emplace(suggestions.begin() + clear_form_offset,
                      std::u16string(u"Clear"), std::u16string(u""),
                      Suggestion::Icon::kNoIcon, SuggestionType::kUndo);
  return suggestions;
}

// Simulates the accessory's delegate going away while the accessory is still
// alive.
void DestroyDelegate(BrowserAutofillManagerForPopupTest& manager) {
  test_api(manager).SetExternalDelegate(nullptr);
}

class AutofillKeyboardAccessoryControllerImplTest
    : public AutofillSuggestionControllerTestBase<
          TestAutofillKeyboardAccessoryControllerAutofillClient<>> {
 protected:
  void SetUp() override {
    AutofillSuggestionControllerTestBase::SetUp();
    client().set_entity_data_manager(std::make_unique<EntityDataManager>(
        client().GetPrefs(), client().GetIdentityManager(),
        client().GetSyncService(), webdata_helper_.autofill_webdata_service(),
        /*history_service=*/nullptr,
        /*pcontext_manager=*/nullptr,
        /*strike_database=*/nullptr,
        /*variation_country_code=*/GeoIpCountryCode("US")));
  }

  void ShowAutofillProfileSuggestion(AutofillProfile complete_profile) {
    personal_data().address_data_manager().AddProfile(complete_profile);
    ShowSuggestions(
        manager(),
        {test::CreateAutofillSuggestion(
            SuggestionType::kAddressEntry, u"Complete autofill profile",
            Suggestion::AutofillProfilePayload(
                Suggestion::Guid(complete_profile.guid())))});
  }

  CreditCard ShowLocalCardSuggestion() {
    CreditCard local_card = test::GetCreditCard();
    personal_data().payments_data_manager().AddCreditCard(local_card);
    ShowSuggestions(manager(),
                    {test::CreateAutofillSuggestion(
                        SuggestionType::kCreditCardEntry, u"Local credit card",
                        Suggestion::Guid(local_card.guid()))});
    return local_card;
  }

  AutofillKeyboardAccessoryControllerImpl& suggestion_controller() {
    return client().suggestion_controller(manager());
  }

  EntityInstance CreatePassport(
      std::vector<EntityInstance::PersonalContextRecordTypePayload::Source>
          sources = {EntityInstance::PersonalContextRecordTypePayload::Source{
              .url = GURL("https://mail.google.com"),
              .metadata = EntityInstance::PersonalContextRecordTypePayload::
                  GmailSourceMetadata{.title = "Flight Confirmation"}}}) {
    return test::GetPassportEntityInstance({
        .guid = "00000000-0000-4000-8000-000000000000",
        .record_type =
            EntityInstance::PersonalContextRecordTypePayload{
                .sources = std::move(sources)},
    });
  }

  void SetEntitiesInClient(std::vector<EntityInstance> entities) {
    client().GetEntityDataManager()->SetPersonalContextEntitiesForTesting(
        std::move(entities));
  }

  void AddLocalEntity(const EntityInstance& entity) {
    client().GetEntityDataManager()->AddOrUpdateEntityInstance(entity);
    webdata_helper_.WaitUntilIdle();
  }

 private:
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  base::test::ScopedFeatureList feature_list_{
      {features::kAutofillAndroidKeyboardAccessoryHoverPreview,
       features::kAutofillAmbientAutofillSuppression}};
};

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionRespectsTimeout) {
  // Calls before the threshold are ignored.
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(400));

  // Only now suggestions should be accepted.
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

// Tests that reshowing the suggestions resets the accept threshold.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionTimeoutIsUpdatedOnUiUpdate) {
  // Calls before the threshold are ignored.
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAddress);
  // Calls before the threshold are ignored.
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(400));

  // Show the suggestions again (simulating, e.g., a click somewhere slightly
  // different).
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAddress);
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);

  // After waiting again, suggestions become acceptable.
  task_environment()->FastForwardBy(base::Milliseconds(500));
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

// Tests that updating datalist values resets the accept threshold.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionTimeoutIsUpdatedOnDataListUpdate) {
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  }

  ShowSuggestions(manager(), {SuggestionType::kDatalistEntry,
                              SuggestionType::kAddressEntry});
  task_environment()->FastForwardBy(base::Milliseconds(500));

  // Mutating the datalist shifts the address entry to index 0 and must reset
  // the acceptance barrier.
  client().suggestion_controller(manager()).UpdateDataListValues({});
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);

  // After waiting 500ms again, suggestions become acceptable.
  task_environment()->FastForwardBy(base::Milliseconds(500));
  check.Call();
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

// Tests that calling `Show()` on the controller shows the view.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, ShowCallsView) {
  // Ensure that controller and view have been created.
  client().suggestion_controller(manager());

  EXPECT_CALL(*client().popup_view(), Show());
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry",
                                         SuggestionType::kAutocompleteEntry)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);
}

// Tests that calling `Hide()` on the controller hides and destroys the view.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, HideDestroysView) {
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry",
                                         SuggestionType::kAutocompleteEntry)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);

  EXPECT_CALL(*client().popup_view(), Hide);
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kTabGone);
  // The keyboard accessory view is destroyed synchronously.
  EXPECT_FALSE(client().popup_view());
}

// Tests that calling `Hide()` on the controller forwards the hiding reason
// to the delegate.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       HideForwardsReasonToDelegate) {
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry",
                                         SuggestionType::kAutocompleteEntry)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);

  EXPECT_CALL(manager().external_delegate(),
              OnSuggestionsHidden(SuggestionHidingReason::kRendererEvent));

  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kRendererEvent);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_UnrelatedSuggestionType) {
  ShowSuggestions(
      manager(),
      {Suggestion(u"Entry", SuggestionType::kAddressFieldByFieldFilling)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAddress);

  EXPECT_FALSE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, nullptr));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_InvalidUniqueId) {
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressFieldByFieldFilling,
                                 u"Entry", Suggestion::Guid("1111"))});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAddress);

  EXPECT_FALSE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, nullptr));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_Autocomplete) {
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry",
                                         SuggestionType::kAutocompleteEntry)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);
  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          u"Autocomplete entry",
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_DELETE_AUTOCOMPLETE_SUGGESTION_CONFIRMATION_BODY),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/true));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_LocalCreditCard) {
  CreditCard local_card = ShowLocalCardSuggestion();
  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          local_card.CardNameAndLastFourDigits(),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_DELETE_CREDIT_CARD_SUGGESTION_CONFIRMATION_BODY),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/true));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_ServerCreditCard) {
  CreditCard server_card = test::GetMaskedServerCard();
  personal_data().test_payments_data_manager().AddServerCreditCard(server_card);

  ShowSuggestions(manager(),
                  {test::CreateAutofillSuggestion(
                      SuggestionType::kCreditCardEntry, u"Server credit card",
                      Suggestion::Guid(server_card.guid()))});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kCreditCard);

  EXPECT_FALSE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, nullptr));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_CompleteAutofillProfile) {
  AutofillProfile complete_profile = test::GetFullProfile();
  ShowAutofillProfileSuggestion(complete_profile);
  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          complete_profile.GetRawInfo(ADDRESS_HOME_CITY),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_DELETE_PROFILE_SUGGESTION_CONFIRMATION_BODY),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/true));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_CompleteAutofillHomeProfile) {
  AutofillProfile complete_profile = test::GetFullProfile();
  test_api(complete_profile)
      .set_record_type(AutofillProfile::RecordType::kAccountHome);
  ShowAutofillProfileSuggestion(complete_profile);
  std::u16string email =
      base::UTF8ToUTF16(GetPrimaryAccountInfoFromBrowserContext(
                            web_contents()->GetBrowserContext())
                            ->GetEmail());
  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_REMOVE_HOME_PROFILE_SUGGESTION_CONFIRMATION_TITLE),
          l10n_util::GetStringFUTF16(
              IDS_AUTOFILL_REMOVE_HOME_PROFILE_SUGGESTION_CONFIRMATION_BODY,
              email),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_REMOVE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/false));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_CompleteAutofillWorkProfile) {
  AutofillProfile complete_profile = test::GetFullProfile();
  test_api(complete_profile)
      .set_record_type(AutofillProfile::RecordType::kAccountWork);
  ShowAutofillProfileSuggestion(complete_profile);
  std::u16string email =
      base::UTF8ToUTF16(GetPrimaryAccountInfoFromBrowserContext(
                            web_contents()->GetBrowserContext())
                            ->GetEmail());
  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_REMOVE_WORK_PROFILE_SUGGESTION_CONFIRMATION_TITLE),
          l10n_util::GetStringFUTF16(
              IDS_AUTOFILL_REMOVE_WORK_PROFILE_SUGGESTION_CONFIRMATION_BODY,
              email),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_REMOVE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/false));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_CompleteAutofillAccountNameEmailProfile) {
  AutofillProfile complete_profile = test::GetFullProfile();
  test_api(complete_profile)
      .set_record_type(AutofillProfile::RecordType::kAccountNameEmail);
  ShowAutofillProfileSuggestion(complete_profile);
  std::u16string email =
      base::UTF8ToUTF16(GetPrimaryAccountInfoFromBrowserContext(
                            web_contents()->GetBrowserContext())
                            ->GetEmail());
  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_REMOVE_ACCOUNT_NAME_AND_EMAIL_PROFILE_SUGGESTION_CONFIRMATION_TITLE),
          l10n_util::GetStringFUTF16(
              IDS_AUTOFILL_REMOVE_ACCOUNT_NAME_AND_EMAIL_PROFILE_SUGGESTION_CONFIRMATION_BODY,
              email),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_REMOVE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/false));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       GetRemovalConfirmationText_AutofillProfile_EmptyCity) {
  AutofillProfile profile = test::GetFullProfile();
  profile.ClearFields({ADDRESS_HOME_CITY});
  personal_data().address_data_manager().AddProfile(profile);
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry,
                                 u"Autofill profile without city",
                                 Suggestion::AutofillProfilePayload(
                                     Suggestion::Guid(profile.guid())))});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAddress);

  RemovalConfirmationText confirmation_text;
  EXPECT_TRUE(
      client().suggestion_controller(manager()).GetRemovalConfirmationText(
          0, &confirmation_text));
  EXPECT_THAT(
      confirmation_text,
      MatchesConfirmationText(
          u"Autofill profile without city",
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_DELETE_PROFILE_SUGGESTION_CONFIRMATION_BODY),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON),
          /*is_body_link_empty=*/true));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_WithValidSources) {
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});
  EXPECT_EQ(suggestion_controller().GetMainFillingProduct(),
            FillingProduct::kAutofillAi);

  // Autofill AI suggestions cannot be deleted via standard
  // GetRemovalConfirmationText.
  EXPECT_FALSE(suggestion_controller().GetRemovalConfirmationText(0, nullptr));

  // Trigger Autofill AI suggestion details dialog.
  EXPECT_CALL(
      *client().popup_view(),
      ShowAutofillAiSuggestionDetails(
          base::StrCat({passport.type().GetNameForI18n(),
                        autofill::kLabelSeparator, u"Pippi Långstrump"}),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_BODY),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_SECONDARY_BUTTON),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_PRIMARY_BUTTON),
          ElementsAre(Source{
              .url = GURL("https://mail.google.com"),
              .metadata = GmailSourceMetadata{.title = "Flight Confirmation"}}),
          _))
      .WillOnce(RunOnceCallback<5>(/*confirmed=*/true));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion(suggestion))
      .WillOnce(Return(true));

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
  EXPECT_TRUE(suggestion_controller().GetSuggestions().empty());
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Suppression.ConfirmationDialogResult",
      EntitySuppressionConfirmationDialogResult::kAccepted, 1);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_CappedAtMaxDisplayedSources) {
  EntityInstance passport = CreatePassport({
      Source{.url = GURL("https://mail.google.com/1"),
             .metadata = GmailSourceMetadata{.title = "Flight Confirmation"}},
      Source{.url = GURL("https://photos.google.com/1"),
             .metadata = PhotosSourceMetadata{}},
      Source{.url = GURL("http://example.com/2"),
             .metadata = GmailSourceMetadata{.title = "Receipt"}},
      Source{.url = GURL("https://photos.google.com/3"),
             .metadata = PhotosSourceMetadata{}},
      Source{.url = GURL("https://photos.google.com/4"),
             .metadata = PhotosSourceMetadata{}},
      Source{.url = GURL("https://photos.google.com/5"),
             .metadata = PhotosSourceMetadata{}},
      Source{.url = GURL("https://photos.google.com/6"),
             .metadata = PhotosSourceMetadata{}},
  });
  SetEntitiesInClient({passport});

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(
      *client().popup_view(),
      ShowAutofillAiSuggestionDetails(
          base::StrCat({passport.type().GetNameForI18n(),
                        autofill::kLabelSeparator, u"Pippi Långstrump"}),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_BODY),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_SECONDARY_BUTTON),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_PRIMARY_BUTTON),
          ElementsAre(
              Source{.url = GURL("https://mail.google.com/1"),
                     .metadata =
                         GmailSourceMetadata{.title = "Flight Confirmation"}},
              Source{.url = GURL("https://photos.google.com/1"),
                     .metadata = PhotosSourceMetadata{}},
              Source{.url = GURL("http://example.com/2"),
                     .metadata = GmailSourceMetadata{.title = "Receipt"}},
              Source{.url = GURL("https://photos.google.com/3"),
                     .metadata = PhotosSourceMetadata{}},
              Source{.url = GURL("https://photos.google.com/4"),
                     .metadata = PhotosSourceMetadata{}}),
          _))
      .WillOnce(RunOnceCallback<5>(/*confirmed=*/false));

  EXPECT_TRUE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_NonPersonalContextEntityRejected) {
  EntityInstance passport = test::GetPassportEntityInstance({
      .guid = "00000000-0000-4000-8000-000000000000",
      .record_type = EntityInstance::LocalRecordTypePayload{},
  });
  AddLocalEntity(passport);

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails).Times(0);
  EXPECT_FALSE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_RemoveSuggestionFails) {
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails)
      .WillOnce(RunOnceCallback<5>(/*confirmed=*/true));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion(suggestion))
      .WillOnce(Return(false));

  EXPECT_TRUE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
  EXPECT_EQ(suggestion_controller().GetSuggestions().size(), 1u);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_StaleSuggestionNotRemoved) {
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});

  Suggestion suggestion1(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion1.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion1});

  base::OnceCallback<void(bool)> captured_dialog_callback;
  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails)
      .WillOnce([&](const std::u16string& title, const std::u16string& body,
                    const std::u16string& confirm_button_text,
                    const std::u16string& primary_button_text,
                    std::vector<Source> sources,
                    base::OnceCallback<void(bool)> dialog_callback) {
        captured_dialog_callback = std::move(dialog_callback);
      });

  EXPECT_TRUE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
  ASSERT_FALSE(captured_dialog_callback.is_null());

  // Suggestions change while dialog is open.
  Suggestion suggestion2(u"Autocomplete", SuggestionType::kAutocompleteEntry);
  ShowSuggestions(manager(), {suggestion2});

  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion).Times(0);
  std::move(captured_dialog_callback).Run(/*confirmed=*/true);
  EXPECT_EQ(suggestion_controller().GetSuggestions().size(), 1u);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_Dismissed) {
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(
      *client().popup_view(),
      ShowAutofillAiSuggestionDetails(
          base::StrCat({passport.type().GetNameForI18n(),
                        autofill::kLabelSeparator, u"Pippi Långstrump"}),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_BODY),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_SECONDARY_BUTTON),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_PRIMARY_BUTTON),
          /*sources=*/_, _))
      .WillOnce(RunOnceCallback<5>(/*confirmed=*/false));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion).Times(0);

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Suppression.ConfirmationDialogResult",
      EntitySuppressionConfirmationDialogResult::kCancelled, 1);
}

// Tests that confirming the suppression dialog hides the accessory if the
// delegate went away while the dialog was open.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_HidesIfDelegateIsGoneWhenDialogCloses) {
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});
  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  base::OnceCallback<void(bool)> on_dialog_closed;
  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails)
      .WillOnce(MoveArg<5>(&on_dialog_closed));
  ASSERT_TRUE(controller.ShowAutofillAiSuggestionDetails(0));
  DestroyDelegate(manager());

  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  std::move(on_dialog_closed).Run(/*confirmed=*/true);
}

// Tests that the accessory hides instead of updating if suppressing a
// suggestion destroys the delegate.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_HidesIfDelegateIsDestroyedOnRemoval) {
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});
  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(),
                  {suggestion, Suggestion(u"Autocomplete entry",
                                          SuggestionType::kAutocompleteEntry)});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails)
      .WillOnce(RunOnceCallback<5>(/*confirmed=*/true));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion)
      .WillOnce([this](const Suggestion&) {
        DestroyDelegate(manager());
        return true;
      });
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  EXPECT_TRUE(controller.ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_Rtl) {
  base::test::ScopedRestoreICUDefaultLocale scoped_locale("ar");
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(
      *client().popup_view(),
      ShowAutofillAiSuggestionDetails(
          base::StrCat({u"Pippi Långstrump", autofill::kLabelSeparator,
                        passport.type().GetNameForI18n()}),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_BODY),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_SECONDARY_BUTTON),
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_PRIMARY_BUTTON),
          /*sources=*/_, _));

  EXPECT_TRUE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillAmbientAutofillSuppression);
  EntityInstance passport = CreatePassport();
  SetEntitiesInClient({passport});

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails).Times(0);
  EXPECT_FALSE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_NonAiSuggestionReturnsFalse) {
  const auto suggestion =
      Suggestion(u"Autocomplete entry", SuggestionType::kAutocompleteEntry);
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails).Times(0);
  EXPECT_FALSE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_NonExistentEntityReturnsFalse) {
  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(
      EntityInstance::EntityId(base::Uuid::GenerateRandomV4()));
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails).Times(0);
  EXPECT_FALSE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowAutofillAiSuggestionDetails_NonPersonalContextEntityReturnsFalse) {
  EntityInstance local_passport = test::GetPassportEntityInstance({
      .guid = "00000000-0000-4000-8000-000000000001",
      .record_type = EntityInstance::RecordType::kLocal,
  });
  AddLocalEntity(local_passport);

  Suggestion suggestion(u"Passport", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(local_passport.guid());
  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(*client().popup_view(), ShowAutofillAiSuggestionDetails).Times(0);
  EXPECT_FALSE(suggestion_controller().ShowAutofillAiSuggestionDetails(0));
}

// Tests that a call to `RemoveSuggestion()` leads to a deletion confirmation
// dialog and, on accepting that dialog, to the deletion of the suggestion and
// the a11y announcement that it was deleted.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, RemoveAfterConfirmation) {
  const auto suggestion =
      Suggestion(u"Autocomplete entry", SuggestionType::kAutocompleteEntry);
  ShowSuggestions(manager(), {suggestion});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);
  ASSERT_TRUE(client().popup_view());

  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce(base::test::RunOnceCallback<4>(/*confirmed=*/true));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion(suggestion))
      .WillOnce(Return(true));

  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(
      /*index=*/0));
}

// Tests that deleting a suggestion resets selected_suggestion_index to nullopt.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RemoveSuggestion_ResetsSelectedSuggestionIndex) {
  const auto suggestion1 =
      Suggestion(u"Autocomplete entry 1", SuggestionType::kAutocompleteEntry);
  const auto suggestion2 =
      Suggestion(u"Autocomplete entry 2", SuggestionType::kAutocompleteEntry);
  ShowSuggestions(manager(), {suggestion1, suggestion2});
  ASSERT_TRUE(client().popup_view());

  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(1);
  EXPECT_EQ(test_api(controller).selected_suggestion_index(), 1);

  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce(RunOnceCallback<4>(/*confirmed=*/true));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion(suggestion1))
      .WillOnce(Return(true));

  EXPECT_TRUE(controller.RemoveSuggestion(/*index=*/0));

  EXPECT_EQ(test_api(controller).selected_suggestion_index(), std::nullopt);
}

// Tests that an accessory whose delegate is gone is not recycled, even if the
// caller passes a delegate that is gone, too.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MayRecycleIsFalseWithoutDelegate) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  const LocalFrameToken frame_token = controller.GetAnchorFrameToken();
  const AutofillSuggestionTriggerSource trigger_source =
      controller.GetSuggestionTriggerSource();
  ASSERT_TRUE(
      controller.MayRecycle(manager().external_delegate().GetWeakPtrForTest(),
                            web_contents(), frame_token, trigger_source));

  DestroyDelegate(manager());
  EXPECT_FALSE(controller.MayRecycle(/*delegate=*/nullptr, web_contents(),
                                     frame_token, trigger_source));
}

// Tests that accepting a suggestion hides the accessory if the delegate is
// gone.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionWithoutDelegateHidesAccessory) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);
  DestroyDelegate(manager());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  controller.AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
  histogram_tester.ExpectTotalCount("Autofill.SuggestionAccepted.Method", 0);
}

// Tests that confirming the deletion dialog hides the accessory if the delegate
// went away while the dialog was open.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RemoveSuggestionHidesAccessoryIfDelegateIsGoneWhenDialogCloses) {
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry",
                                         SuggestionType::kAutocompleteEntry)});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  base::OnceCallback<void(bool)> on_dialog_closed;
  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce(MoveArg<4>(&on_dialog_closed));
  ASSERT_TRUE(controller.RemoveSuggestion(/*index=*/0));
  DestroyDelegate(manager());

  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  std::move(on_dialog_closed).Run(/*confirmed=*/true);
}

// Tests that the accessory hides instead of updating if removing a suggestion
// destroys the delegate.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RemoveSuggestionHidesAccessoryIfDelegateIsDestroyedOnRemoval) {
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry 1",
                                         SuggestionType::kAutocompleteEntry),
                              Suggestion(u"Autocomplete entry 2",
                                         SuggestionType::kAutocompleteEntry)});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce(RunOnceCallback<4>(/*confirmed=*/true));
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion)
      .WillOnce([this](const Suggestion&) {
        DestroyDelegate(manager());
        return true;
      });
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  EXPECT_TRUE(controller.RemoveSuggestion(/*index=*/0));
}

// Tests that showing suggestions hides the accessory if the delegate is gone.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowWithoutDelegateHidesAccessory) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
}

// Tests that the delegate is not told about shown suggestions if showing the
// view hides the accessory.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShowDoesNotNotifyDelegateIfShowingViewHidesAccessory) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());

  EXPECT_CALL(*client().popup_view(), Show).WillOnce([&controller] {
    controller.Hide(SuggestionHidingReason::kViewDestroyed);
  });
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsShown).Times(0);
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
}

// Tests that selecting a suggestion hides the accessory if the delegate is
// gone.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       SelectSuggestionWithoutDelegateHidesAccessory) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  controller.SelectSuggestion(/*index=*/0);
}

// Tests that no deletion dialog is opened if the delegate is gone.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RemoveSuggestionWithoutDelegateHidesAccessory) {
  ShowSuggestions(manager(), {Suggestion(u"Autocomplete entry",
                                         SuggestionType::kAutocompleteEntry)});
  AutofillSuggestionControllerForTest& controller =
      client().suggestion_controller(manager());
  DestroyDelegate(manager());

  EXPECT_CALL(*client().popup_view(), ConfirmDeletion).Times(0);
  EXPECT_CALL(controller, Hide(SuggestionHidingReason::kStaleData));
  EXPECT_FALSE(controller.RemoveSuggestion(/*index=*/0));
}

// Tests that updating suggestions via Show() resets selected_suggestion_index
// to nullopt.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       Show_ResetsSelectedSuggestionIndex) {
  ShowSuggestions(manager(),
                  {test::CreateAutofillSuggestion(SuggestionType::kAddressEntry,
                                                  u"Address 1"),
                   test::CreateAutofillSuggestion(SuggestionType::kAddressEntry,
                                                  u"Address 2")});
  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(0);
  EXPECT_EQ(test_api(controller).selected_suggestion_index(), 0);

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address 2")});
  EXPECT_EQ(test_api(controller).selected_suggestion_index(), std::nullopt);
}

// Tests that if suggestions are updated while a deletion confirmation dialog is
// open, confirming the deletion of the old suggestion does not result in
// deleting a wrong suggestion at a stale index.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RemoveSuggestion_StaleIndexDeletesWrongSuggestion) {
  const auto suggestion1 =
      Suggestion(u"Autocomplete entry 1", SuggestionType::kAutocompleteEntry);
  const auto suggestion2 =
      Suggestion(u"Autocomplete entry 2", SuggestionType::kAutocompleteEntry);

  ShowSuggestions(manager(), {suggestion1, suggestion2});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);
  ASSERT_TRUE(client().popup_view());

  base::OnceCallback<void(bool)> captured_deletion_callback;
  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce([&](const std::u16string& title, const std::u16string& body,
                    const std::u16string& body_link,
                    const std::u16string& confirm_button_text,
                    base::OnceCallback<void(bool)> deletion_callback) {
        captured_deletion_callback = std::move(deletion_callback);
      });

  // User long-presses suggestion at index 0
  EXPECT_TRUE(client().suggestion_controller(manager()).RemoveSuggestion(
      /*index=*/0));
  ASSERT_FALSE(captured_deletion_callback.is_null());

  // While dialog is pending, suggestions list changes
  const auto suggestion3 =
      Suggestion(u"Autocomplete entry 3", SuggestionType::kAutocompleteEntry);
  ShowSuggestions(manager(), {suggestion2, suggestion3});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);

  // When user confirms deletion dialog, suggestion1 is no longer in
  // suggestions_, so RemoveSuggestion is NEVER called.
  EXPECT_CALL(manager().external_delegate(), RemoveSuggestion).Times(0);

  std::move(captured_deletion_callback).Run(/*confirmed=*/true);
}

// When a suggestion is accepted, the popup is hidden inside
// `delegate->DidAcceptSuggestion()`. On Android, some code is still being
// executed after hiding. This test makes sure no use-after-free, null pointer
// dereferencing or other memory violations occur.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionIsMemorySafe) {
  ShowSuggestions(manager(), {SuggestionType::kPasswordEntry});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kPassword);
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion)
      .WillOnce([this]() {
        client().suggestion_controller(manager()).Hide(
            SuggestionHidingReason::kAcceptSuggestion);
      });
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionForwardsWasObscured) {
  ShowSuggestions(manager(), {SuggestionType::kAddressEntry});
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(
      manager().external_delegate(),
      DidAcceptSuggestion(
          _,
          Field(&AutofillSuggestionDelegate::SuggestionMetadata::was_obscured,
                true),
          _, _));
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/true);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionWithLoadingPayloadDoesNotHide) {
  Suggestion suggestion(u"Passport number", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(
      EntityInstance::EntityId("guid"), /*requires_server_fetch=*/true);
  ShowSuggestions(manager(), {std::move(suggestion)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutofillAi);
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);

  // This should not call manual_filling_controller->Hide().
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       AcceptSuggestionWithoutLoadingPayloadHides) {
  Suggestion suggestion(u"Autocomplete entry", SuggestionType::kFillAutofillAi);
  suggestion.payload = Suggestion::AutofillAiPayload(
      EntityInstance::EntityId("guid"), /*requires_server_fetch=*/false);
  ShowSuggestions(manager(), {std::move(suggestion)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutofillAi);
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion)
      .WillOnce([this]() {
        client().suggestion_controller(manager()).Hide(
            SuggestionHidingReason::kAcceptSuggestion);
      });

  // This should call manual_filling_controller->Hide().
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       SkipsViewShowIfSuggestionIsLoading) {
  Suggestion suggestion(u"Passport entry", SuggestionType::kFillAutofillAi);
  suggestion.is_loading = Suggestion::IsLoading(true);

  // Ensure that controller and view have been created.
  client().suggestion_controller(manager());

  // ShowSuggestions calls controller->Show() which normally calls view->Show().
  // But because is_loading is true, view->Show() should be skipped.
  EXPECT_CALL(*client().popup_view(), Show()).Times(0);

  ShowSuggestions(manager(), {std::move(suggestion)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutofillAi);
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       DoesNotAcceptUnacceptableSuggestions) {
  Suggestion suggestion(u"Open the pod bay doors, HAL",
                        SuggestionType::kAutocompleteEntry);
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  ShowSuggestions(manager(), {std::move(suggestion)});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kAutocomplete);
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);
}

// Tests that the `KeyboardAccessoryController` moves "clear form" suggestions
// to the front.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, ReorderUpdatedSuggestions) {
  const std::vector<Suggestion> suggestions =
      CreateSuggestionsWithUndoOrClearEntry(/*clear_form_offset=*/2);
  // Force creation of controller and view.
  client().suggestion_controller(manager());
  EXPECT_CALL(*client().popup_view(), Show);
  ShowSuggestions(manager(), suggestions);

  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kPassword);

  EXPECT_THAT(client().suggestion_controller(manager()).GetSuggestions(),
              ElementsAre(suggestions[2], suggestions[0], suggestions[1],
                          suggestions[3]));
}

TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       UseAdditionalLabelForElidedLabel) {
  auto label_is = [](std::u16string label) {
    return ElementsAre(ElementsAre(Suggestion::Text(std::move(label))));
  };

  ShowSuggestions(manager(), CreateSuggestionsWithUndoOrClearEntry(
                                 /*clear_form_offset=*/1));

  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kPassword);

  // The 1st item is usually not visible (something like clear form) and has an
  // empty label. But it needs to be handled since UI might ask for it anyway.
  EXPECT_THAT(
      client().suggestion_controller(manager()).GetSuggestionLabelsAt(0),
      label_is(std::u16string()));

  // If there is a label, use it but cap at 8 bullets.
  EXPECT_THAT(
      client().suggestion_controller(manager()).GetSuggestionLabelsAt(1),
      label_is(u"********"));

  // If the label is empty, use the additional label:
  EXPECT_THAT(
      client().suggestion_controller(manager()).GetSuggestionLabelsAt(2),
      label_is(u"psl.origin.eg ********"));

  // If the password has less than 8 bullets, show the exact amount.
  EXPECT_THAT(
      client().suggestion_controller(manager()).GetSuggestionLabelsAt(3),
      label_is(u"***"));
}

// This is a regression test for crbug.com/41195069 to ensure that we don't
// crash when suggestions updates race with user selections.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, SelectInvalidSuggestion) {
  ShowSuggestions(manager(),
                  {SuggestionType::kInsecureContextPaymentDisabledMessage});
  EXPECT_EQ(client().suggestion_controller(manager()).GetMainFillingProduct(),
            FillingProduct::kNone);

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);

  // The following should not crash:
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/0,  // Non-acceptable type.
      AutofillMetrics::SuggestionAcceptedMethod::kTap, /*was_obscured=*/false);
  client().suggestion_controller(manager()).AcceptSuggestion(
      /*index=*/1,  // Out of bounds!
      AutofillMetrics::SuggestionAcceptedMethod::kTap, /*was_obscured=*/false);
}

// Tests that the profile deletion metric is recorded as true (accepted) when
// the user confirms the deletion dialog.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RecordsAcceptedDeletionMetric) {
  base::HistogramTester histogram_tester;
  AutofillProfile complete_profile = test::GetFullProfile();
  ShowAutofillProfileSuggestion(complete_profile);
  ASSERT_TRUE(client().popup_view());

  // Simulate user accepting deletion dialog.
  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce(base::test::RunOnceCallback<4>(/*confirmed=*/true));
  client().suggestion_controller(manager()).RemoveSuggestion(/*index=*/0);

  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.Total", 1, 1);
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Any.Total", 1,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.LocalOrSyncable", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.Any.LocalOrSyncable", 1, 1);
}

// Tests that the profile deletion metric is recorded as false (canceled) when
// the user cancels the deletion dialog.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       RecordsCanceledDeletionMetric) {
  base::HistogramTester histogram_tester;
  AutofillProfile complete_profile = test::GetFullProfile();
  ShowAutofillProfileSuggestion(complete_profile);
  ASSERT_TRUE(client().popup_view());

  // Simulate user cancelling deletion dialog.
  EXPECT_CALL(*client().popup_view(), ConfirmDeletion)
      .WillOnce(base::test::RunOnceCallback<4>(/*confirmed=*/false));
  client().suggestion_controller(manager()).RemoveSuggestion(/*index=*/0);

  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.Total", 0, 1);
  histogram_tester.ExpectUniqueSample("Autofill.ProfileDeleted.Any.Total", 0,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.KeyboardAccessory.LocalOrSyncable", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.ProfileDeleted.Any.LocalOrSyncable", 0, 1);
}

// Tests that calling `SelectSuggestion()` notifies the delegate to preview the
// suggestion.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, SelectSuggestion) {
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion);
  client().suggestion_controller(manager()).SelectSuggestion(0);
}

// Tests that calling `SelectSuggestion()` with an out-of-bounds index safely
// returns without crashing or notifying the delegate.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       SelectSuggestionOutOfBoundsDoesNotCrash) {
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion).Times(0);
  // This index is out of bounds but should return early instead of crashing:
  client().suggestion_controller(manager()).SelectSuggestion(1);
}

// Tests that calling `UnselectSuggestion()` notifies the delegate to clear
// the previewed form.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, UnselectSuggestion) {
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});

  EXPECT_CALL(manager().external_delegate(), ClearPreviewedForm);
  client().suggestion_controller(manager()).UnselectSuggestion();
}

// Tests that calling `SelectSuggestion()` does not notify the delegate when
// the hover preview feature is disabled.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       SelectSuggestionDisabledWithoutFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillAndroidKeyboardAccessoryHoverPreview);
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion).Times(0);
  client().suggestion_controller(manager()).SelectSuggestion(0);
}

// Tests that calling `UnselectSuggestion()` does not notify the delegate when
// the hover preview feature is disabled.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       UnselectSuggestionDisabledWithoutFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillAndroidKeyboardAccessoryHoverPreview);
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});

  EXPECT_CALL(manager().external_delegate(), ClearPreviewedForm).Times(0);
  client().suggestion_controller(manager()).UnselectSuggestion();
}

// Tests that selecting an unselectable suggestion clears any active form
// preview instead of selecting the suggestion.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       SelectUnselectableSuggestionClearsPreview) {
  Suggestion unselectable_suggestion =
      test::CreateAutofillSuggestion(SuggestionType::kAddressEntry, u"Address");
  unselectable_suggestion.acceptability =
      Suggestion::Acceptability::kUnselectableAndUnacceptable;

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                  SuggestionType::kAddressEntry, u"Address"),
                              unselectable_suggestion});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion);
  EXPECT_CALL(manager().external_delegate(), ClearPreviewedForm);
  client().suggestion_controller(manager()).SelectSuggestion(0);
  client().suggestion_controller(manager()).SelectSuggestion(1);
}

// Tests that selecting an unacceptable but selectable suggestion notifies the
// delegate to preview the suggestion.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       SelectUnacceptableButSelectableSuggestionPreviews) {
  Suggestion suggestion =
      test::CreateAutofillSuggestion(SuggestionType::kAddressEntry, u"Address");
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;

  ShowSuggestions(manager(), {suggestion});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion);
  client().suggestion_controller(manager()).SelectSuggestion(0);
}

// Tests that hiding the keyboard accessory clears any active form preview.
TEST_F(AutofillKeyboardAccessoryControllerImplTest, HidingClearsPreview) {
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});

  EXPECT_CALL(manager().external_delegate(), DidSelectSuggestion);
  EXPECT_CALL(manager().external_delegate(), ClearPreviewedForm);
  EXPECT_CALL(manager().external_delegate(), OnSuggestionsHidden);
  client().suggestion_controller(manager()).SelectSuggestion(0);
  client().suggestion_controller(manager()).Hide(
      SuggestionHidingReason::kUserAborted);
}

// Tests that shown, selected, and accepted milestones are logged when a mouse
// is attached.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MouseMetricsLogsShownSelectedAndAccepted) {
  ui::ScopedSetPointerAndHoverTypesForTesting scoped_pointer_types(
      ui::POINTER_TYPE_FINE, ui::HOVER_TYPE_HOVER);
  base::HistogramTester histogram_tester;

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});
  client().suggestion_controller(manager()).SelectSuggestion(0);
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);
  client().suggestion_controller(manager()).AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kMouse,
      /*was_obscured=*/false);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionSelected,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionAccepted,
                        1)));

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse.Address"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionSelected,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionAccepted,
                        1)));
}

// Tests that multiple SelectSuggestion calls within the same session emit
// kSuggestionSelected only once.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MouseMetricsDeduplicatesSelection) {
  ui::ScopedSetPointerAndHoverTypesForTesting scoped_pointer_types(
      ui::POINTER_TYPE_FINE, ui::HOVER_TYPE_HOVER);
  base::HistogramTester histogram_tester;

  ShowSuggestions(manager(),
                  {test::CreateAutofillSuggestion(SuggestionType::kAddressEntry,
                                                  u"Address 1"),
                   test::CreateAutofillSuggestion(SuggestionType::kAddressEntry,
                                                  u"Address 2")});
  client().suggestion_controller(manager()).SelectSuggestion(0);
  client().suggestion_controller(manager()).SelectSuggestion(1);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionSelected,
                        1)));
}

// Tests that multiple ShowSuggestions calls within the same session emit
// kAccessoryShown only once.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MouseMetricsDeduplicatesShown) {
  ui::ScopedSetPointerAndHoverTypesForTesting scoped_pointer_types(
      ui::POINTER_TYPE_FINE, ui::HOVER_TYPE_HOVER);
  base::HistogramTester histogram_tester;

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});
  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address 2")});

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        1)));
}

// Tests that accepting directly via touch (without prior selection) logs Shown
// and Accepted, but not Selected.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MouseMetricsDirectTouchAcceptLogsShownAndAcceptedWithoutSelected) {
  ui::ScopedSetPointerAndHoverTypesForTesting scoped_pointer_types(
      ui::POINTER_TYPE_FINE, ui::HOVER_TYPE_HOVER);
  base::HistogramTester histogram_tester;

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);
  client().suggestion_controller(manager()).AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionAccepted,
                        1)));
}

// Tests that Recycle() resets the session state so that subsequent Show and
// Select calls emit new metrics.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MouseMetricsRecycleResetsSession) {
  ui::ScopedSetPointerAndHoverTypesForTesting scoped_pointer_types(
      ui::POINTER_TYPE_FINE, ui::HOVER_TYPE_HOVER);
  base::HistogramTester histogram_tester;

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});
  client().suggestion_controller(manager()).SelectSuggestion(0);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        1),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionSelected,
                        1)));

  client().suggestion_controller(manager()).Recycle(
      PopupControllerCommon(FormGlobalId(manager().driver().GetFrameToken(),
                                         test::MakeFormRendererId()),
                            FieldGlobalId(manager().driver().GetFrameToken(),
                                          test::MakeFieldRendererId()),
                            {}, base::i18n::UNKNOWN_DIRECTION),
      /*form_control_ax_id=*/0);

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address 2")});
  client().suggestion_controller(manager()).SelectSuggestion(0);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.KeyboardAccessoryInteraction.WithMouse"),
      BucketsAre(Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kAccessoryShown,
                        2),
                 Bucket(AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                            kSuggestionSelected,
                        2)));
}

// Tests that no mouse metrics are logged when no mouse is connected.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       MouseMetricsNotLoggedWithoutMouse) {
  ui::ScopedSetPointerAndHoverTypesForTesting scoped_pointer_types(
      ui::POINTER_TYPE_COARSE, ui::HOVER_TYPE_NONE);
  base::HistogramTester histogram_tester;

  ShowSuggestions(manager(), {test::CreateAutofillSuggestion(
                                 SuggestionType::kAddressEntry, u"Address")});
  client().suggestion_controller(manager()).SelectSuggestion(0);
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);
  client().suggestion_controller(manager()).AcceptSuggestion(
      0, AutofillMetrics::SuggestionAcceptedMethod::kTap,
      /*was_obscured=*/false);

  histogram_tester.ExpectTotalCount(
      "Autofill.KeyboardAccessoryInteraction.WithMouse", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.KeyboardAccessoryInteraction.WithMouse.Address", 0);
}

// Tests that arrow Left/Right do not navigate suggestions before the user
// has entered the suggestion navigation mode with arrow Up/Down. Instead, the
// events are propagated so that they move the text caret.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ArrowKeysDoNotNavigateSuggestionsBeforeArrowUpOrDown) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });

  auto& controller = client().suggestion_controller(manager());

  EXPECT_CALL(*manual_filling_view(), Navigate).Times(0);
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RIGHT)));
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_LEFT)));
}

// Tests that arrow Up/Down enters the suggestion navigation mode, and that
// pressing it again has no effect: the suggestion stays selected and arrow
// Left/Right still navigates.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ArrowUpDownHasNoEffectDuringSuggestionNavigation) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });

  auto& controller = client().suggestion_controller(manager());

  // Arrow Down enters the navigation mode and selects the first suggestion.
  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kForward))
      .WillOnce([&] {
        controller.SelectSuggestion(0);
        return true;
      });
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_DOWN)));
  EXPECT_EQ(test_api(controller).selected_suggestion_index(), 0);

  // Further presses are consumed, but do not change the selection.
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_UP)));
  EXPECT_EQ(test_api(controller).selected_suggestion_index(), 0);
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_DOWN)));
  EXPECT_EQ(test_api(controller).selected_suggestion_index(), 0);

  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kForward))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RIGHT)));
}

// Tests that keyboard navigation forwards events to ManualFillingController
// once the suggestion navigation mode is active.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       KeyboardNavigationDelegatesToManualFillingController) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });

  auto& controller = client().suggestion_controller(manager());

  // Enter the suggestion navigation mode.
  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kForward))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_DOWN)));

  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kForward))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RIGHT)));

  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kBackward))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_LEFT)));
}

// Tests that arrow Down neither enters the suggestion navigation mode nor
// consumes the event if the accessory bar has no suggestion to navigate to.
// Otherwise the key press would be swallowed without any visible effect.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ArrowDownDoesNotEnterSuggestionNavigationModeIfNavigationFails) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                  });

  auto& controller = client().suggestion_controller(manager());

  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kForward))
      .WillOnce(testing::Return(false));
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_DOWN)));

  // Since the navigation mode was not entered, arrow Left/Right still move the
  // text caret.
  EXPECT_CALL(*manual_filling_view(), Navigate).Times(0);
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RIGHT)));
}

// Tests that pressing Tab accepts the selected suggestion without consuming the
// event so that focus can advance to the next element.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       TabKeyAcceptsSuggestionAndDoesNotConsumeEvent) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(0);

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  // Tab should accept the suggestion but return false so focus advances.
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_TAB)));
}

// Tests that pressing Shift+Tab accepts the selected suggestion without
// consuming the event so that focus can move to the previous element.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ShiftTabKeyAcceptsSuggestionAndDoesNotConsumeEvent) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(0);

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  // Shift+Tab should accept the suggestion but return false so focus moves
  // back.
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(
                       ui::VKEY_TAB, blink::WebInputEvent::kShiftKey)));
}

// Tests that pressing Tab with a non-Shift modifier (e.g. Ctrl or Alt) does not
// accept the suggestion so system and browser shortcuts are not hijacked.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       TabKeyWithNonShiftModifierDoesNotAcceptSuggestion) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(0);

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);
  // Ctrl+Tab (switch tabs) should not accept the suggestion and return false.
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(
                       ui::VKEY_TAB, blink::WebInputEvent::kControlKey)));

  // Alt+Tab (switch apps) should not accept the suggestion and return false.
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(
                       ui::VKEY_TAB, blink::WebInputEvent::kAltKey)));
}

// Tests that pressing Tab when no suggestion is selected does not accept any
// suggestion and allows normal tab navigation.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       TabKeyWithoutSelectionDoesNotAcceptSuggestion) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_TAB)));
}

// Tests that pressing Return accepts the selected suggestion and consumes the
// event to prevent accidental form submission.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ReturnKeyAcceptsSuggestionAndConsumesEvent) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(0);

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion);
  // Enter should accept the suggestion and return true to prevent form
  // submission.
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RETURN)));
}

// Tests that pressing Return with a modifier (e.g. Ctrl, Shift, or Alt) does
// not accept the suggestion and allows the event to propagate.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ReturnKeyWithModifierDoesNotAcceptSuggestion) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());
  controller.SelectSuggestion(0);

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(
                       ui::VKEY_RETURN, blink::WebInputEvent::kControlKey)));
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(
                       ui::VKEY_RETURN, blink::WebInputEvent::kShiftKey)));
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(
                       ui::VKEY_RETURN, blink::WebInputEvent::kAltKey)));
}

// Tests that pressing Return when no suggestion is selected does not accept any
// suggestion and allows normal Return handling (e.g. submitting the form).
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       ReturnKeyWithoutSelectionDoesNotAcceptSuggestion) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                  });
  task_environment()->FastForwardBy(
      AutofillSuggestionController::kIgnoreEarlyClicksOnSuggestionsDuration);

  auto& controller = client().suggestion_controller(manager());

  EXPECT_CALL(manager().external_delegate(), DidAcceptSuggestion).Times(0);
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RETURN)));
}

// Tests that selecting a suggestion by hovering it with the mouse enters the
// navigation mode, so that arrow Left/Right immediately continue navigating
// from the hovered suggestion.
TEST_F(AutofillKeyboardAccessoryControllerImplTest,
       HoveringSuggestionEntersSuggestionNavigationMode) {
  ShowSuggestions(manager(),
                  {
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 1"),
                      test::CreateAutofillSuggestion(
                          SuggestionType::kAddressEntry, u"Address 2"),
                  });

  auto& controller = client().suggestion_controller(manager());

  controller.SelectSuggestion(1);

  EXPECT_CALL(*manual_filling_view(), Navigate(NavigationAction::kForward))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(test_api(controller)
                  .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RIGHT)));

  // Once the mouse stops hovering the suggestion, arrow Left/Right move the
  // text caret again.
  controller.UnselectSuggestion();

  EXPECT_CALL(*manual_filling_view(), Navigate).Times(0);
  EXPECT_FALSE(test_api(controller)
                   .HandleKeyPressEvent(CreateKeyPressEvent(ui::VKEY_RIGHT)));
}

// TODO(crbug.com/542535472): Add renderer test for preview on Android.

}  // namespace
}  // namespace autofill
