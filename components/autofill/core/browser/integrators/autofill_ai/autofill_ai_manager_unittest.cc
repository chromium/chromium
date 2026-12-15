// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"

#include "base/containers/flat_set.h"
#include "base/i18n/language_tag.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_format_string.h"
#include "components/autofill/core/browser/autofill_trigger_source.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/personal_context_entity_metadata_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance_test_api.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager_test_api.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/metrics/payments/wallet_reminder_notice_metrics.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/network/autofill_ai/mock_autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/network/autofill_ai/mock_wallet_pass_access_manager.h"
#include "components/autofill/core/browser/network/autofill_ai/wallet_pass_access_manager.h"
#include "components/autofill/core/browser/payments/test_payments_autofill_client.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/browser/proto/server.pb.h"
#include "components/autofill/core/browser/strike_databases/payments/test_strike_database.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/browser/webdata/personal_context/personal_context_entity_metadata_sync_bridge.h"
#include "components/autofill/core/browser/webdata/personal_context/personal_context_entity_metadata_sync_bridge_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/consent_auditor/fake_consent_auditor.h"
#include "components/signin/public/base/consent_level.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/protocol/user_consent_types.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "components/wallet/core/common/wallet_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

// TODO(crbug.com/389629573): Refactor this test to handle only the
// implementation under `features::kAutofillAiWithDataSchema`
// flag.
namespace autofill {
namespace {

using enum SuggestionType;
using AutofillAiPayload = Suggestion::AutofillAiPayload;
using ::base::test::RunOnceCallback;
using ::base::test::RunOnceCallbackRepeatedly;
using test::GetPassportEntityInstance;
using test::GetVehicleEntityInstance;
using test::GetVehicleEntityInstanceWithRandomGuid;
using test::MaskEntityInstance;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ByRef;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::MockFunction;
using ::testing::NiceMock;
using ::testing::Optional;
using ::testing::Pointer;
using ::testing::Property;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::SizeIs;
using ::testing::Truly;
using ::testing::VariantWith;
using ::testing::WithArgs;

// Note that the UI contexts are populated with non-existent dummy string IDs.
constexpr auto kAcceptBubble =
    AutofillClient::AutofillAiBubbleResult::kAccepted;
constexpr auto kAcceptEdits =
    AutofillClient::AutofillAiBubbleResult::kEditAccepted;
const AutofillClient::EntityImportUIContext kAcceptUIContext(
    /*accepted_consent_string_ids=*/std::vector<int>{123, 456},
    /*accept_button_string_id=*/234);
constexpr auto kDeclineBubble = AutofillClient::AutofillAiBubbleResult::kClosed;
const AutofillClient::EntityImportUIContext kDeclineUIContext(
    /*accepted_consent_string_ids=*/std::vector<int>{123},
    /*accept_button_string_id=*/345);
constexpr auto kIgnoreBubble =
    AutofillClient::AutofillAiBubbleResult::kNotInteracted;
const AutofillClient::EntityImportUIContext kIgnoreUIContext(
    /*accepted_consent_string_ids=*/std::vector<int>{123},
    /*accept_button_string_id=*/std::nullopt);

auto HasType(SuggestionType expected_type) {
  return Field("Suggestion::type", &Suggestion::type, Eq(expected_type));
}

auto HasAttributeWithValue(AttributeType attribute_type,
                           std::u16string value,
                           const base::i18n::LanguageTag& app_locale =
                               base::i18n::GetKnownLanguageTag("en-US")) {
  return Truly([=](const EntityInstance& entity) {
    if (entity.type() != attribute_type.entity_type()) {
      return false;
    }
    base::optional_ref<const AttributeInstance> attribute =
        entity.attribute(attribute_type);
    return attribute && attribute->GetCompleteInfo(app_locale) == value;
  });
}

auto PassportWithNumber(std::u16string number) {
  return HasAttributeWithValue(
      AttributeType(AttributeTypeName::kPassportNumber), std::move(number),
      /*app_locale=*/base::i18n::GetKnownLanguageTag("und"));
}

auto VehicleWithLicensePlate(std::u16string license_plate) {
  return HasAttributeWithValue(
      AttributeType(AttributeTypeName::kVehiclePlateNumber),
      std::move(license_plate),
      /*app_locale=*/base::i18n::GetKnownLanguageTag("und"));
}

Matcher<EntityInstance> HasRecordType(EntityInstance::RecordType record_type) {
  return Property(&EntityInstance::record_type, record_type);
}

// Returns an action that mimics a successful response to a
// WalletPassAccessManager save request.
auto ReplyWithMaskedEntity() {
  return [](const EntityInstance& entity_to_upload,
            WalletPassAccessManager::UpsertEntityInstanceCallback callback) {
    std::move(callback).Run(MaskEntityInstance(entity_to_upload));
  };
}

class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() = default;
  MockAutofillClient(const MockAutofillClient&) = delete;
  MockAutofillClient& operator=(const MockAutofillClient&) = delete;
  ~MockAutofillClient() override = default;

  MOCK_METHOD(void,
              ShowEntityImportBubble,
              (EntityInstance entity,
               std::optional<EntityInstance> old_entity,
               bool save_is_synchronous,
               LegalMessageLines public_passes_notice,
               EntityImportPromptResultCallback prompt_result_callback),
              (override));
  MOCK_METHOD(void, CloseEntityImportBubble, (), (override));
  MOCK_METHOD(void, ShowAutofillAiLocalSaveNotification, (), (override));
  MOCK_METHOD(void, ShowAutofillAiPreFetchFailureNotification, (), (override));
  MOCK_METHOD(PersonalContextEntityMetadataManager*,
              GetPersonalContextEntityMetadataManager,
              (),
              (override));

  MockWalletPassAccessManager* GetWalletPassAccessManager() override {
    return &wallet_pass_access_manager_;
  }

 private:
  NiceMock<MockWalletPassAccessManager> wallet_pass_access_manager_;
};

class MockWalletReminderNoticeManager
    : public payments::WalletReminderNoticeManager {
 public:
  explicit MockWalletReminderNoticeManager(AutofillClient* client)
      : payments::WalletReminderNoticeManager(client) {}
  ~MockWalletReminderNoticeManager() override = default;

  MOCK_METHOD(void, ShowWalletReminderNotice, (FlowType), (override));
};

class AutofillAiManagerTest
    : public testing::Test,
      public WithTestAutofillClientDriverManager<NiceMock<MockAutofillClient>,
                                                 TestAutofillDriver> {
 public:
  AutofillAiManagerTest() {
    // AutofillAiWalletPrivatePasses is default enabled everywhere except on
    // iOS. Explicitly enable to avoid discrepancies in test expectations.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kAutofillAiWithDataSchema,
                              features::kAutofillAiServerModel,
                              features::kAutofillAiWalletPrivatePasses},
        /*disabled_features=*/{});
    InitAutofillClient();
    CreateAndActivateAutofillDriver();
    autofill_client().set_sync_service(&sync_service_);
    autofill_client().GetSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kPayments, true);
    autofill_client().set_entity_data_manager(
        std::make_unique<EntityDataManager>(
            autofill_client().GetPrefs(),
            autofill_client().GetIdentityManager(),
            autofill_client().GetSyncService(),
            webdata_helper_.autofill_webdata_service(),
            /*history_service=*/nullptr, &pcontext_manager_,
            /*strike_database=*/nullptr,
            /*variation_country_code=*/GeoIpCountryCode("US")));
    autofill_client().SetUpPrefsAndIdentityForAutofillAi();
    autofill_client().set_personal_context_access_manager(&pcontext_manager_);
    autofill_client().GetEntityDataManager()->SetReauthAvailability(true);
    ON_CALL(*autofill_client().GetWalletPassAccessManager(),
            GetDetailsForUpsertPass)
        .WillByDefault(RunOnceCallbackRepeatedly<1>(
            WalletPassAccessManager::GetDetailsForUpsertPassResponse{
                .user_eligibility =
                    WalletPassAccessManager::UserEligibility::kIneligible}));
    manager_ = std::make_unique<AutofillAiManager>(&autofill_client(),
                                                   &strike_database_);
  }
  void TearDown() override { DestroyAutofillClient(); }

  std::u16string GetValueFromEntity(
      const EntityInstance entity,
      AttributeType attribute,
      const base::i18n::LanguageTag& app_locale =
          base::i18n::GetKnownLanguageTag("und")) {
    return entity.attribute(attribute)->GetCompleteInfo(app_locale);
  }

  std::u16string GetValueFromEntityForAttributeTypeName(
      const EntityInstance entity,
      AttributeTypeName type,
      const base::i18n::LanguageTag& app_locale =
          base::i18n::GetKnownLanguageTag("und")) {
    AttributeType attribute_type = AttributeType(type);
    base::optional_ref<const AttributeInstance> instance =
        entity.attribute(attribute_type);
    CHECK(instance);
    return instance->GetInfo(attribute_type.field_type(), app_locale,
                             /*format_string=*/std::nullopt);
  }

  // Given a `FormStructure` sets `field_types_predictions` for each field in
  // the form.
  void AddPredictionsToFormStructure(
      FormStructure& form_structure,
      const std::vector<std::vector<FieldType>>& field_types_predictions) {
    CHECK_EQ(form_structure.field_count(), field_types_predictions.size());
    for (size_t i = 0; i < form_structure.field_count(); ++i) {
      std::vector<AutofillQueryResponse::FormSuggestion::FieldSuggestion::
                      FieldPrediction>
          predictions_for_field;
      for (FieldType type : field_types_predictions[i]) {
        AutofillQueryResponse::FormSuggestion::FieldSuggestion::FieldPrediction
            prediction;
        prediction.set_type(type);
        predictions_for_field.push_back(prediction);
      }

      form_structure.field(i)->set_server_predictions(predictions_for_field);
    }
  }

  void AddOrUpdateEntityInstance(EntityInstance entity) {
    edm().AddOrUpdateEntityInstance(std::move(entity));
    webdata_helper_.WaitUntilIdle();
  }

  void RemoveEntityInstance(EntityInstance::EntityId guid) {
    edm().RemoveEntityInstance(guid);
    webdata_helper_.WaitUntilIdle();
  }

  void AddAutofillProfile() {
    autofill_client()
        .GetPersonalDataManager()
        .address_data_manager()
        .AddProfile(test::GetFullProfile());
  }

  base::span<const EntityInstance> GetEntityInstances() {
    webdata_helper_.WaitUntilIdle();
    return edm().GetEntityInstances();
  }

  void WaitForWebDataIdle() { webdata_helper_.WaitUntilIdle(); }

  EntityDataManager& edm() { return *autofill_client().GetEntityDataManager(); }
  AutofillAiManager& manager() { return *manager_; }
  TestStrikeDatabase& strike_database() { return strike_database_; }
  MockAutofillAiPersonalContextAccessManager& pcontext_manager() {
    return pcontext_manager_;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;
  test::AutofillUnitTestEnvironment autofill_test_env_;
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  syncer::TestSyncService sync_service_;
  NiceMock<MockAutofillAiPersonalContextAccessManager> pcontext_manager_;
  TestStrikeDatabase strike_database_;
  std::unique_ptr<AutofillAiManager> manager_;
};

// Tests that the user receives a filling suggestion when interacting with
// a field that has AutofillAi predictions.
TEST_F(AutofillAiManagerTest,
       GetSuggestionsTriggeringFieldIsAutofillAi_ReturnFillingSuggestion) {
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  FormStructure form_structure = FormStructure(form);
  AddPredictionsToFormStructure(form_structure, {{PASSPORT_NUMBER}});

  AddOrUpdateEntityInstance(GetPassportEntityInstance());
  EXPECT_THAT(manager().GetSuggestions(form_structure, form.fields().front()),
              ElementsAre(HasType(kFillAutofillAi), HasType(kSeparator),
                          HasType(kManageAutofillAiIdentityDocs)));
}

// Tests that observing `OnFieldTypesDetermined` updates logger readiness
// without an explicit `UpdateLoggerReadinessData()` or `GetSuggestions()` call.
TEST_F(AutofillAiManagerTest, OnFieldTypesDetermined_UpdatesLoggerReadiness) {
  AddOrUpdateEntityInstance(GetPassportEntityInstance());
  auto form_structure = std::make_unique<FormStructure>(
      test::GetFormData({.fields = {{.role = PASSPORT_NUMBER}}}));
  AddPredictionsToFormStructure(*form_structure, {{PASSPORT_NUMBER}});
  FormStructure* form = test_api(autofill_manager())
                            .AddSeenFormStructure(std::move(form_structure));

  autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFieldTypesDetermined, form->global_id(),
      AutofillManager::Observer::FieldTypeSource::kHeuristicsOrAutocomplete);

  base::HistogramTester histogram_tester;
  manager().OnFormSubmitted(*form, /*ukm_source_id=*/{}, /*allow_prompt=*/true);
  histogram_tester.ExpectUniqueSample("Autofill.Ai.KeyMetrics.FillingReadiness",
                                      1, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingReadiness.Passport", 1, 1);
}

// Tests that PrefetchContext is executed.
TEST_F(AutofillAiManagerTest, OnAfterLoadedServerPredictions_TriggersFetch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{"ambient_autofill_supported_entity_types", "Passport"}});
  auto form_structure = std::make_unique<FormStructure>(
      test::GetFormData({.fields = {{.role = PASSPORT_NUMBER}}}));
  AddPredictionsToFormStructure(*form_structure, {{PASSPORT_NUMBER}});
  FormGlobalId form_id = form_structure->global_id();
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  EXPECT_CALL(
      pcontext_manager(),
      PrefetchContext(ElementsAre(EntityType(EntityTypeName::kPassport))));

  manager().OnAfterLoadedServerPredictions(autofill_manager(), {form_id});
}

// Tests that PrefetchContext is not executed if the enablement state is
// disabled.
TEST_F(AutofillAiManagerTest,
       OnAfterLoadedServerPredictions_EnablementDisabled_DoesNotTriggerFetch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{"ambient_autofill_supported_entity_types", "Passport"}});
  autofill_client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);

  auto form_structure = std::make_unique<FormStructure>(
      test::GetFormData({.fields = {{.role = PASSPORT_NUMBER}}}));
  AddPredictionsToFormStructure(*form_structure, {{PASSPORT_NUMBER}});
  FormGlobalId form_id = form_structure->global_id();
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  EXPECT_CALL(pcontext_manager(), PrefetchContext).Times(0);
  manager().OnAfterLoadedServerPredictions(autofill_manager(), {form_id});
}

// Tests that PrefetchContext only fetches non-SPII types if the client
// doesn't support re-auth, and filters out SPII types.
TEST_F(AutofillAiManagerTest,
       OnAfterLoadedServerPredictions_NoReauth_FiltersOutSpiiKeepNonSpii) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{features::kAutofillAmbientAutofill,
        {{"ambient_autofill_supported_entity_types",
          "Passport,Flight Reservation"}}},
       {features::debug::kAutofillAiForceOptIn, {}},
       {features::kAutofillAiWithDataSchema, {}},
       {features::kAutofillAiWalletFlightReservation, {}}},
      /*disabled_features=*/{});
  autofill_client().GetEntityDataManager()->SetReauthAvailability(false);

  // PASSPORT_NUMBER is a SPII type.
  // FLIGHT_RESERVATION_FLIGHT_NUMBER is a non-SPII type.
  auto form_structure = std::make_unique<FormStructure>(test::GetFormData(
      {.fields = {{.role = PASSPORT_NUMBER},
                  {.role = FLIGHT_RESERVATION_FLIGHT_NUMBER}}}));
  AddPredictionsToFormStructure(
      *form_structure, {{PASSPORT_NUMBER}, {FLIGHT_RESERVATION_FLIGHT_NUMBER}});
  FormGlobalId form_id = form_structure->global_id();
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  EXPECT_CALL(pcontext_manager(), PrefetchContext(ElementsAre(EntityType(
                                      EntityTypeName::kFlightReservation))));
  manager().OnAfterLoadedServerPredictions(autofill_manager(), {form_id});
}

// Tests that OnAutofillAiSuggestionsShown sets
// kAutofillAiPrivateInferenceNoticeShownTimestamp when
// kAutofillAiPrivateInferenceNotice is in the shown suggestions.
TEST_F(
    AutofillAiManagerTest,
    OnAutofillAiSuggestionsShown_SetsPrivateInferenceNoticeFirstShownTimestamp) {
  // `AutofillAiManagerTest` opts the user in by default, which sets
  // `kAutofillAiPrivateInferenceNoticeShownTimestamp`. Clear it to simulate a
  // user who has not seen the notice yet (and is thus opted out).
  autofill_client().GetPrefs()->ClearPref(
      prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp);
  FormStructure form_structure(
      test::GetFormData({.fields = {{.role = PASSPORT_NUMBER}}}));

  EXPECT_EQ(autofill_client().GetPrefs()->GetTime(
                prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp),
            base::Time());

  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0),
      {Suggestion(SuggestionType::kAutofillAiPrivateInferenceNotice)},
      /*metadata=*/{}, /*ukm_source_id=*/{},
      /*update_suggestions_callback=*/{});

  EXPECT_NE(autofill_client().GetPrefs()->GetTime(
                prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp),
            base::Time());
}

// Tests that showing only a collapsed domain-fallback submenu parent item in
// the root popup (without opening the sub-popup) does not record Autofill AI
// filling suggestions as shown.
TEST_F(AutofillAiManagerTest,
       OnAutofillAiSuggestionsShown_FallbackSubPopupNotOpened) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiOrder};
  const EntityInstance order = test::GetOrderEntityInstance({
      .id = u"ORD-123",
      .merchant_domain = u"merchant.example",
  });
  edm().OnPrefetchContextComplete(pcontext_manager(),
                                  std::vector<EntityInstance>{order});
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("https://other-site.example"));

  FormData form = test::GetFormData(
      {.fields = {{.role = ORDER_ID}}, .url = "https://other-site.example"});
  FormStructure form_structure(form);
  AddPredictionsToFormStructure(form_structure, {{ORDER_ID}});
  manager().UpdateLoggerReadinessData(form_structure);

  std::vector<Suggestion> root_suggestions =
      manager().GetSuggestions(form_structure, form.fields()[0]);
  ASSERT_FALSE(root_suggestions.empty());
  ASSERT_EQ(root_suggestions[0].type, SuggestionType::kAutofillAiOtherOrders);
  ASSERT_FALSE(root_suggestions[0].children.empty());

  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0), root_suggestions,
      /*metadata=*/{}, /*ukm_source_id=*/{},
      /*update_suggestions_callback=*/{});

  base::HistogramTester histogram_tester;
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{},
                            /*allow_prompt=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingAssistance.Order.PersonalContext", false,
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.KeyMetrics.FillingAcceptance.Order.PersonalContext", 0);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Funnel.Submitted.SuggestionAfterReadiness.Order."
      "PersonalContext",
      false, 1);
}

// Tests that opening a domain-fallback sub-popup marks the child
// `kFillAutofillAi` suggestions as shown so `FillingAcceptance` is recorded as
// false when the form is submitted without accepting a suggestion.
TEST_F(AutofillAiManagerTest,
       OnAutofillAiSuggestionsShown_FallbackSubPopupOpenedAndIgnored) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiShipment};
  const EntityInstance shipment = test::GetShipmentEntityInstance({
      .tracking_number = u"TRK-999",
      .carrier_domain = u"carrier.example",
  });
  edm().OnPrefetchContextComplete(pcontext_manager(),
                                  std::vector<EntityInstance>{shipment});
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("https://other-site.example"));

  FormData form =
      test::GetFormData({.fields = {{.role = SHIPMENT_TRACKING_NUMBER}},
                         .url = "https://other-site.example"});
  FormStructure form_structure(form);
  AddPredictionsToFormStructure(form_structure, {{SHIPMENT_TRACKING_NUMBER}});
  manager().UpdateLoggerReadinessData(form_structure);

  std::vector<Suggestion> root_suggestions =
      manager().GetSuggestions(form_structure, form.fields()[0]);
  ASSERT_FALSE(root_suggestions.empty());
  ASSERT_EQ(root_suggestions[0].type,
            SuggestionType::kAutofillAiOtherShipments);
  ASSERT_FALSE(root_suggestions[0].children.empty());

  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0), root_suggestions,
      /*metadata=*/{}, /*ukm_source_id=*/{},
      /*update_suggestions_callback=*/{});
  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0), root_suggestions[0].children,
      /*metadata=*/{.multi_index = {0}}, /*ukm_source_id=*/{},
      /*update_suggestions_callback=*/{});

  base::HistogramTester histogram_tester;
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{},
                            /*allow_prompt=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingAssistance.Shipment.PersonalContext",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingAcceptance.Shipment.PersonalContext",
      false, 1);
}

// Tests that opening a Personal Context attribution/remove submenu does not
// record Autofill AI filling suggestions as shown.
TEST_F(AutofillAiManagerTest,
       OnAutofillAiSuggestionsShown_AttributionSubPopupIgnored) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiOrder};
  const EntityInstance order = test::GetOrderEntityInstance({
      .id = u"ORD-123",
      .merchant_domain = u"merchant.example",
  });
  edm().OnPrefetchContextComplete(pcontext_manager(),
                                  std::vector<EntityInstance>{order});

  FormData form = test::GetFormData(
      {.fields = {{.role = ORDER_ID}}, .url = "https://other-site.example"});
  FormStructure form_structure(form);
  AddPredictionsToFormStructure(form_structure, {{ORDER_ID}});
  manager().UpdateLoggerReadinessData(form_structure);

  Suggestion source_attribution(SuggestionType::kAutofillAiSourceAttribution);
  source_attribution.payload = Suggestion::AutofillAiPayload(order.guid());
  Suggestion remove_entity(SuggestionType::kRemoveAutofillAi);
  remove_entity.payload = Suggestion::AutofillAiPayload(order.guid());

  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0),
      {source_attribution, remove_entity},
      /*metadata=*/{.multi_index = {0}}, /*ukm_source_id=*/{},
      /*update_suggestions_callback=*/{});

  base::HistogramTester histogram_tester;
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{},
                            /*allow_prompt=*/true);

  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.KeyMetrics.FillingAcceptance.Order.PersonalContext", 0);
  EXPECT_EQ(manager().GetRecentUserInteractionForHats(form.global_id()),
            std::nullopt);
}

class AutofillAiManagerImportFormTest : public AutofillAiManagerTest {
 public:
  AutofillAiManagerImportFormTest() { edm().SetReauthAvailability(true); }

  static constexpr char kDefaultUrl[] = "https://example.com";
  static constexpr char16_t kDefaultVehicleOwner[] = u"Jane Doe";
  static constexpr char16_t kDefaultPassportNumber[] = u"123";
  static constexpr char16_t kDefaultLicensePlate[] = u"XC-12-34";
  static constexpr char16_t kOtherLicensePlate[] = u"567435";

  [[nodiscard]] std::unique_ptr<FormStructure> CreateFormStructure(
      const std::vector<FieldType>& field_types_predictions,
      std::string url = std::string(kDefaultUrl)) {
    test::FormDescription form_description{.url = std::move(url)};
    for (FieldType field_type : field_types_predictions) {
      form_description.fields.emplace_back(
          test::FieldDescription({.role = field_type}));
    }
    auto form_structure =
        std::make_unique<FormStructure>(test::GetFormData(form_description));
    for (size_t i = 0; i < form_structure->field_count(); ++i) {
      AutofillQueryResponse::FormSuggestion::FieldSuggestion::FieldPrediction
          prediction;
      prediction.set_type(form_description.fields[i].role);
      form_structure->field(i)->set_server_predictions({prediction});
    }
    return form_structure;
  }

  [[nodiscard]] std::unique_ptr<FormStructure> CreatePassportForm(
      std::u16string passport_number = std::u16string(kDefaultPassportNumber),
      std::string url = std::string(kDefaultUrl),
      std::u16string name = u"Jon Doe") {
    std::unique_ptr<FormStructure> form = CreateFormStructure(
        {NAME_FULL, PASSPORT_NUMBER, PHONE_HOME_WHOLE_NUMBER}, std::move(url));
    form->field(0)->set_value(std::move(name));
    form->field(1)->set_value(std::move(passport_number));
    return form;
  }

  [[nodiscard]] std::unique_ptr<FormStructure> CreateVehicleForm(
      std::u16string license_plate = std::u16string(kDefaultLicensePlate),
      std::string url = std::string(kDefaultUrl)) {
    std::unique_ptr<FormStructure> form =
        CreateFormStructure({NAME_FULL, VEHICLE_LICENSE_PLATE}, std::move(url));
    form->field(0)->set_value(kDefaultVehicleOwner);
    form->field(1)->set_value(std::move(license_plate));
    return form;
  }

  std::u16string GetValueFromEntity(
      const EntityInstance entity,
      AttributeType attribute,
      const base::i18n::LanguageTag& app_locale =
          base::i18n::GetKnownLanguageTag("und")) {
    return entity.attribute(attribute)->GetCompleteInfo(app_locale);
  }

  std::u16string GetValueFromEntityForAttributeTypeName(
      const EntityInstance entity,
      AttributeTypeName type,
      const base::i18n::LanguageTag& app_locale =
          base::i18n::GetKnownLanguageTag("und")) {
    AttributeType attribute_type = AttributeType(type);
    base::optional_ref<const AttributeInstance> instance =
        entity.attribute(attribute_type);
    CHECK(instance);
    return instance->GetInfo(attribute_type.field_type(), app_locale,
                             /*format_string=*/std::nullopt);
  }

  MockWalletPassAccessManager& wallet_manager() {
    return *autofill_client().GetWalletPassAccessManager();
  }

  consent_auditor::FakeConsentAuditor& consent_auditor() {
    return static_cast<consent_auditor::FakeConsentAuditor&>(
        *autofill_client().GetConsentAuditor());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAutofillAiWalletVehicleRegistration};
};

// Tests that Chrome prompts the user to save when they edit an entity filled
// from read-only personal context data, but does NOT prompt if they submit it
// without edits.
TEST_F(AutofillAiManagerImportFormTest,
       PromptToSaveEditedPersonalContextEntity) {
  // 1. Create a read-only personal context passport entity.
  EntityInstance pcontext_passport = test::GetPassportEntityInstance({
      .name = u"Jon Doe",
      .number = u"123",
      .expiry_date = u"2026-01-01",
      .record_type = EntityInstance::RecordType::kPersonalContext,
      .are_attributes_read_only = EntityInstance::AreAttributesReadOnly(true),
  });
  edm().SetPersonalContextEntitiesForTesting({pcontext_passport});

  // 2. Scenario A: The user submits the form with an edited expiration date.
  // The observed entity has number "123" and expiry date "2030-01-01".
  std::unique_ptr<FormStructure> form_edited = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PASSPORT_EXPIRATION_DATE}, kDefaultUrl);
  form_edited->field(0)->set_value(u"Jon Doe");
  form_edited->field(1)->set_value(u"123");
  form_edited->field(2)->set_value(u"2030-01-01");
  form_edited->field(2)->set_format_string_unless_overruled(
      AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  // We expect ShowEntityImportBubble to be called to save the edited entity.
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(PassportWithNumber(u"123"), _, _, _, _))
      .WillOnce(
          RunOnceCallback<4>(kDeclineBubble, std::nullopt, kDeclineUIContext));

  EXPECT_TRUE(manager().OnFormSubmitted(*form_edited, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // 3. Scenario B: The user submits the form WITHOUT editing anything.
  // The observed entity matches the personal context entity exactly (subset).
  std::unique_ptr<FormStructure> form_not_edited = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PASSPORT_EXPIRATION_DATE}, kDefaultUrl);
  form_not_edited->field(0)->set_value(u"Jon Doe");
  form_not_edited->field(1)->set_value(u"123");
  form_not_edited->field(2)->set_value(u"2026-01-01");
  form_not_edited->field(2)->set_format_string_unless_overruled(
      AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  // We expect ShowEntityImportBubble NOT to be called.
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);

  EXPECT_FALSE(manager().OnFormSubmitted(*form_not_edited, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

class AutofillAiManagerPersonalContextSaveTest
    : public AutofillAiManagerImportFormTest {
 public:
  AutofillAiManagerPersonalContextSaveTest() {
    std::unique_ptr<PersonalContextEntityMetadataSyncBridge> bridge =
        CreateTestPersonalContextEntityMetadataSyncBridge();
    EXPECT_TRUE(base::test::RunUntil([&]() { return bridge->IsLoaded(); }));
    entity_metadata_manager_ =
        std::make_unique<PersonalContextEntityMetadataManager>(
            std::move(bridge));
    ON_CALL(autofill_client(), GetPersonalContextEntityMetadataManager)
        .WillByDefault(Return(entity_metadata_manager_.get()));

    masked_passport_ = MaskEntityInstance(test::GetPassportEntityInstance({
        .name = u"Jon Doe",
        .number = u"12345678",
        .country = u"United States",
        .expiry_date = u"2026-01-01",
        .issue_date = u"2020-01-01",
        .record_type = EntityInstance::RecordType::kPersonalContext,
        .are_attributes_read_only = EntityInstance::AreAttributesReadOnly(true),
    }));
    edm().SetPersonalContextEntitiesForTesting({*masked_passport_});
  }

  PersonalContextEntityMetadataManager& entity_metadata_manager() {
    return *entity_metadata_manager_;
  }
  const EntityInstance& masked_passport() const { return *masked_passport_; }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAutofillAiSaveConfirmedPersonalContextEntities};
  std::unique_ptr<PersonalContextEntityMetadataManager>
      entity_metadata_manager_;
  std::optional<EntityInstance> masked_passport_;
};

// Tests that an unconfirmed personal context entity is not offered for save
// when submitted without edits.
TEST_F(AutofillAiManagerPersonalContextSaveTest,
       UnconfirmedEntity_Unedited_DoesNotOfferSave) {
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, PASSPORT_NUMBER}, kDefaultUrl);
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"12345678");

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

// Tests that editing an unconfirmed personal context entity offers to save only
// the data filled in the form, not unsubmitted attributes from the personal
// context entity.
TEST_F(AutofillAiManagerPersonalContextSaveTest,
       UnconfirmedEntity_Edited_OffersOnlyFormData) {
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PASSPORT_EXPIRATION_DATE}, kDefaultUrl);
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"12345678");
  form->field(2)->set_value(u"2030-01-01");
  form->field(2)->set_format_string_unless_overruled(
      AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  std::optional<EntityInstance> offered_entity;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(
          SaveArg<0>(&offered_entity),
          RunOnceCallback<4>(kDeclineBubble, std::nullopt, kDeclineUIContext)));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(offered_entity.has_value());
  EXPECT_THAT(
      *offered_entity,
      AllOf(HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportName), u"Jon Doe"),
            PassportWithNumber(u"12345678"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportExpirationDate),
                u"2030-01-01")));
  EXPECT_FALSE(
      offered_entity
          ->attribute(AttributeType(AttributeTypeName::kPassportCountry))
          .has_value());
  EXPECT_FALSE(
      offered_entity
          ->attribute(AttributeType(AttributeTypeName::kPassportIssueDate))
          .has_value());
}

// Tests that submitting a form filled from a confirmed personal context entity
// without edits offers to save the whole verified entity (reconstructing the
// masked attribute from the form field and keeping unsubmitted unmasked
// attributes) and uploads it to Wallet on acceptance.
TEST_F(AutofillAiManagerPersonalContextSaveTest,
       ConfirmedEntity_Unedited_OffersWholeVerifiedEntityAndSavesToWallet) {
  ASSERT_TRUE(entity_metadata_manager().ConfirmEntity(masked_passport()));

  // The form only contains Name and Number (omitting Country, Issue date, and
  // Expiration date).
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, PASSPORT_NUMBER}, kDefaultUrl);
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"12345678");

  std::optional<EntityInstance> offered_entity;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(_, Eq(std::nullopt),
                                     /*save_is_synchronous=*/false, _, _))
      .WillOnce(DoAll(
          SaveArg<0>(&offered_entity),
          RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext)));
  EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
      .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(offered_entity.has_value());
  EXPECT_EQ(offered_entity->record_type(),
            EntityInstance::RecordType::kServerWallet);
  EXPECT_FALSE(offered_entity->are_attributes_read_only());
  EXPECT_FALSE(offered_entity->IsMaskedEntity());
  EXPECT_NE(offered_entity->guid(), masked_passport().guid());
  EXPECT_THAT(
      *offered_entity,
      AllOf(HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportName), u"Jon Doe"),
            PassportWithNumber(u"12345678"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportCountry),
                u"United States"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportIssueDate),
                u"2020-01-01"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportExpirationDate),
                u"2026-01-01")));

  // Wait for the DB write first so `RunUntil()` only polls in-memory state
  // while `ThreadPool` deduplicates the personal context entity, avoiding
  // nested `RunLoop`s inside `RunUntil()`'s idle callback.
  WaitForWebDataIdle();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return edm().GetEntityInstances().size() == 1u; }));
  base::span<const EntityInstance> saved = edm().GetEntityInstances();
  EXPECT_EQ(saved[0].record_type(), EntityInstance::RecordType::kServerWallet);
}

// Tests that when Wallet saving is disabled, accepting the save prompt for a
// confirmed personal context entity saves the whole verified entity locally.
TEST_F(AutofillAiManagerPersonalContextSaveTest,
       ConfirmedEntity_Unedited_SavesWholeEntityLocallyWhenWalletDisabled) {
  autofill_client().GetSyncService()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPayments, false);
  ASSERT_TRUE(entity_metadata_manager().ConfirmEntity(masked_passport()));

  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, PASSPORT_NUMBER}, kDefaultUrl);
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"12345678");

  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(_, Eq(std::nullopt),
                                     /*save_is_synchronous=*/true, _, _))
      .WillOnce(
          RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // Wait for the DB write first so `RunUntil()` only polls in-memory state
  // while `ThreadPool` deduplicates the personal context entity, avoiding
  // nested `RunLoop`s inside `RunUntil()`'s idle callback.
  WaitForWebDataIdle();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return edm().GetEntityInstances().size() == 1u; }));
  base::span<const EntityInstance> saved = edm().GetEntityInstances();
  EXPECT_EQ(saved[0].record_type(), EntityInstance::RecordType::kLocal);
  EXPECT_NE(saved[0].guid(), masked_passport().guid());
  EXPECT_THAT(
      saved[0],
      AllOf(HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportName), u"Jon Doe"),
            PassportWithNumber(u"12345678"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportCountry),
                u"United States"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportIssueDate),
                u"2020-01-01"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kPassportExpirationDate),
                u"2026-01-01")));
}

// Tests that when a confirmed personal context entity is edited in the form
// before submission, Chrome offers to save only the filled form values rather
// than backfilling unsubmitted attributes from the personal context entity.
TEST_F(AutofillAiManagerPersonalContextSaveTest,
       ConfirmedEntity_Edited_OffersOnlyFormData) {
  ASSERT_TRUE(entity_metadata_manager().ConfirmEntity(masked_passport()));

  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PASSPORT_EXPIRATION_DATE}, kDefaultUrl);
  form->field(0)->set_value(u"Jonathan Doe");
  form->field(1)->set_value(u"12345678");
  form->field(2)->set_value(u"2030-01-01");
  form->field(2)->set_format_string_unless_overruled(
      AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  std::optional<EntityInstance> offered_entity;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(
          SaveArg<0>(&offered_entity),
          RunOnceCallback<4>(kDeclineBubble, std::nullopt, kDeclineUIContext)));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(offered_entity.has_value());
  EXPECT_THAT(
      *offered_entity,
      AllOf(
          HasAttributeWithValue(AttributeType(AttributeTypeName::kPassportName),
                                u"Jonathan Doe"),
          PassportWithNumber(u"12345678"),
          HasAttributeWithValue(
              AttributeType(AttributeTypeName::kPassportExpirationDate),
              u"2030-01-01")));
  EXPECT_FALSE(
      offered_entity
          ->attribute(AttributeType(AttributeTypeName::kPassportCountry))
          .has_value());
  EXPECT_FALSE(
      offered_entity
          ->attribute(AttributeType(AttributeTypeName::kPassportIssueDate))
          .has_value());
}

// Tests that if a confirmed personal context entity has a masked attribute that
// was not filled in the submitted form, that remaining masked attribute is
// stripped from the offered entity while unmasked attributes are retained.
TEST_F(AutofillAiManagerPersonalContextSaveTest,
       ConfirmedEntity_StripsRemainingMaskedAttributesNotInForm) {
  EntityInstance base_license =
      MaskEntityInstance(test::GetDriversLicenseEntityInstance({
          .name = u"Jon Doe",
          .region = u"California",
          .number = u"87654321",
          .expiration_date = u"2028-01-01",
          .issue_date = u"2020-01-01",
          .record_type = EntityInstance::RecordType::kPersonalContext,
          .are_attributes_read_only =
              EntityInstance::AreAttributesReadOnly(true),
      }));
  // `MaskEntityInstance()` only masks schema-obfuscated attributes (`Number`),
  // so mark a second attribute as masked to simulate an unsubmitted masked
  // attribute.
  AttributeInstance masked_issue_date = *base_license.attribute(
      AttributeType(AttributeTypeName::kDriversLicenseIssueDate));
  test_api(masked_issue_date).mark_as_masked();
  EntityInstance license_with_extra_masked_attribute =
      base_license.CopyWithUpdatedAttribute(std::move(masked_issue_date));
  edm().SetPersonalContextEntitiesForTesting(
      {license_with_extra_masked_attribute});
  ASSERT_TRUE(entity_metadata_manager().ConfirmEntity(
      license_with_extra_masked_attribute));

  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, DRIVERS_LICENSE_NUMBER}, kDefaultUrl);
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"87654321");

  std::optional<EntityInstance> offered_entity;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(
          SaveArg<0>(&offered_entity),
          RunOnceCallback<4>(kDeclineBubble, std::nullopt, kDeclineUIContext)));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(offered_entity.has_value());
  EXPECT_FALSE(offered_entity->IsMaskedEntity());
  EXPECT_THAT(
      *offered_entity,
      AllOf(HasAttributeWithValue(
                AttributeType(AttributeTypeName::kDriversLicenseName),
                u"Jon Doe"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kDriversLicenseNumber),
                u"87654321"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kDriversLicenseState),
                u"California"),
            HasAttributeWithValue(
                AttributeType(AttributeTypeName::kDriversLicenseExpirationDate),
                u"2028-01-01")));
  EXPECT_FALSE(offered_entity
                   ->attribute(AttributeType(
                       AttributeTypeName::kDriversLicenseIssueDate))
                   .has_value());
}

// Tests that save prompts are only shown three times per url and entity type.
TEST_F(AutofillAiManagerImportFormTest, StrikesForSavePromptsPerUrl) {
  constexpr char16_t kOtherPassportNumber[] = u"67867";

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(PassportWithNumber(kOtherPassportNumber),
                                       _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
    EXPECT_CALL(check, Call);
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
  }

  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(
      manager().OnFormSubmitted(*CreatePassportForm(kOtherPassportNumber),
                                /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // The fourth attempt is ignored.
  EXPECT_FALSE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));

  // But submitting on a different page leads to a prompt.
  check.Call();
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, "https://other.com"),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // And so does submitting a different entity type on the original page.
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreateVehicleForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
}

// Tests that save prompts are only shown three times per strike attribute (in
// this case, passport number).
TEST_F(AutofillAiManagerImportFormTest, StrikesForSavePromptsPerAttribute) {
  constexpr char16_t kOtherPassportNumber[] = u"567435";

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kIgnoreBubble, std::nullopt, kIgnoreUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(3)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(check, Call);
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(PassportWithNumber(kOtherPassportNumber),
                                       _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
  }

  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // The next attempt is ignored, even though it is a different domain.
  EXPECT_FALSE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, "https://other.com"),
      /*ukm_source_id*/ {}, /*allow_prompt=*/true));

  // But submitting a different passport number leads to a prompt.
  check.Call();
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kOtherPassportNumber, "https://other.com"),
      /*ukm_source_id*/ {}, /*allow_prompt=*/true));
}

// Tests that migration prompts are only shown three times per strike attribute
// (in this case, passport number).
TEST_F(AutofillAiManagerImportFormTest,
       StrikesForMigrationPromptsPerAttribute) {
  EntityInstance local_vehicle_entity_default_plate =
      GetVehicleEntityInstanceWithRandomGuid(
          {.name = kDefaultVehicleOwner, .plate = kDefaultLicensePlate});
  // A different vin number is also needed because it is part of the entity
  // strike keys.
  EntityInstance local_vehicle_entity_other_plate_and_vin =
      GetVehicleEntityInstanceWithRandomGuid({.name = kDefaultVehicleOwner,
                                              .plate = kOtherLicensePlate,
                                              .number = u"123"});
  AddOrUpdateEntityInstance(local_vehicle_entity_default_plate);
  AddOrUpdateEntityInstance(local_vehicle_entity_other_plate_and_vin);

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kIgnoreBubble, std::nullopt, kIgnoreUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(3)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(check, Call);
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kOtherLicensePlate), _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
  }

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // The next attempt is ignored, even though it is a different domain.
  std::unique_ptr<FormStructure> different_domain =
      CreateVehicleForm(kDefaultLicensePlate, "https://other.com");
  EXPECT_FALSE(manager().OnFormSubmitted(*different_domain,
                                         /*ukm_source_id*/ {},
                                         /*allow_prompt=*/true));

  // But submitting a different license plate and vin number leads to a prompt.
  std::unique_ptr<FormStructure> different_plate_form =
      CreateVehicleForm(kOtherLicensePlate, "https://other.com");
  check.Call();
  EXPECT_TRUE(manager().OnFormSubmitted(*different_plate_form,
                                        /*ukm_source_id*/ {},
                                        /*allow_prompt=*/true));
}

// Tests that update prompts are only shown three times per entity that is to
// be updated. Tests that accepting a prompt resets the counter.
// Note that for an update prompt to be shown, the name of an existing passport
// number is changed. Changing the passport number would trigger a save.
TEST_F(AutofillAiManagerImportFormTest, StrikesForUpdates) {
  constexpr char16_t kOtherName[] = u"Jane Doe";
  constexpr char16_t kOtherName2[] = u"Jack Doe";

  {
    InSequence s;
    // Accept the first prompt.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));
    EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
        .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));

    // Accept the third prompt.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));
    EXPECT_CALL(wallet_manager(), UpdateWalletEntityInstance)
        .WillOnce(WithArgs<0, 1>(ReplyWithMaskedEntity()));

    // If the user just ignores the prompt, no strikes are recorded.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kIgnoreBubble, std::nullopt, kIgnoreUIContext));

    // Only three more prompts will be shown for the next update because the
    // user declines explicitly.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(3)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
  }

  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // The first dialog was accepted.
  EXPECT_THAT(GetEntityInstances(), SizeIs(1));

  // Simulate three submissions - the last prompt is accepted.
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));

  // Simulate six more submissions - 2 ignored, 3 declined and 1 blocked prompt.
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName2),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName2),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName2),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName2),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName2),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_FALSE(manager().OnFormSubmitted(
      *CreatePassportForm(kDefaultPassportNumber, kDefaultUrl, kOtherName2),
      /*ukm_source_id=*/{}, /*allow_prompt=*/true));
}

// Tests that accepting a save prompt for an entity resets the strike counter
// for that entity type.
TEST_F(AutofillAiManagerImportFormTest, AcceptingResetsStrikesPerUrl) {
  constexpr char16_t kOtherPassportNumber[] = u"56745";
  constexpr char16_t kOtherLicensePlate[] = u"MU-LJ-4500";

  MockFunction<void()> check;
  {
    InSequence s;
    // First, we expect to see two save attempts for a passport and two save
    // attempts for a vehicle.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(check, Call);

    // We accept the next save prompt for a passport form.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));

    // We now only get one more vehicle save prompt (despite submitting a form
    // twice), but two more passport prompts because passport strikes were
    // reset.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kOtherLicensePlate), _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(PassportWithNumber(kOtherPassportNumber),
                                       _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
  }

  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreateVehicleForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreateVehicleForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  check.Call();

  // This one will be accepted.
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));

  // Now attempt to show more dialogs.
  EXPECT_TRUE(manager().OnFormSubmitted(*CreateVehicleForm(kOtherLicensePlate),
                                        /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  // This one will be ignored because strikes were only reset for passports.
  EXPECT_FALSE(manager().OnFormSubmitted(*CreateVehicleForm(kOtherLicensePlate),
                                         /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
  EXPECT_TRUE(
      manager().OnFormSubmitted(*CreatePassportForm(kOtherPassportNumber),
                                /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(
      manager().OnFormSubmitted(*CreatePassportForm(kOtherPassportNumber),
                                /*ukm_source_id=*/{}, /*allow_prompt=*/true));
}

// Tests that accepting a save prompt for an entity resets the strike counter
// for the strike key attributes of that entity.
TEST_F(AutofillAiManagerImportFormTest, AcceptingResetsStrikesPerAttribute) {
  {
    InSequence s;
    // First, we expect to see two save attempts for a passport.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    // We accept the next save prompt for a passport form.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));
    EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
        .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));

    // (User now deletes the passport.)

    // We now get more prompts for the same passport number again.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
  }

  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // This one will be accepted.
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));

  // User deletes the passport.
  ASSERT_THAT(GetEntityInstances(), SizeIs(1));
  RemoveEntityInstance(GetEntityInstances()[0].guid());

  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
}

// Same as above, but the user now accepts the prompt by pressing the "Done"
// button in the editor.
TEST_F(AutofillAiManagerImportFormTest,
       AcceptingEditsResetsStrikesPerAttribute) {
  {
    InSequence s;
    // First, we expect to see two save attempts for a passport.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    // We accept the next save prompt for a passport form.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptEdits, std::nullopt, kAcceptUIContext));
    EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
        .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));

    // (User now deletes the passport.)

    // We now get more prompts for the same passport number again.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    PassportWithNumber(kDefaultPassportNumber), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
  }

  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // This one will be accepted.
  ASSERT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));

  // User deletes the passport.
  ASSERT_THAT(GetEntityInstances(), SizeIs(1));
  RemoveEntityInstance(GetEntityInstances()[0].guid());

  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
}

// Tests that the import prompt is not shown for a private pass when
// `kAutofillRegionalizedPrivatePassesUxRefine` is enabled and the account
// capability is `kUnknown`, while still logging that the capability was
// unknown.
TEST_F(AutofillAiManagerImportFormTest,
       DoesNotShowPrivatePassPromptIfCapabilityUnknown) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillRegionalizedPrivatePassesUxRefine};
  autofill_client().ResetAccountCapabilities();
  autofill_client().SetCanUseModelExecutionFeatures(true);
  autofill_client().SetSupportsWalletPrivatePassesInAutofill(true);
  base::HistogramTester histogram_tester;

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(
      *CreatePassportForm(), /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Import.CapabilityUnknown.EquallyWeightedButtons", true, 1);
}

// Tests that migration prompts are only shown three times per url and entity
// type.
TEST_F(AutofillAiManagerImportFormTest, StrikesForMigrationPromptsPerUrl) {
  // A different vin number is also needed because it is part of the entity
  // strike keys. Otherwise the strike logic would stop showing the prompt but
  // not due to the url, rather the attributes.
  EntityInstance local_vehicle_entity =
      GetVehicleEntityInstanceWithRandomGuid({.name = kDefaultVehicleOwner,
                                              .plate = kDefaultLicensePlate,
                                              .number = u"123"});
  AddOrUpdateEntityInstance(local_vehicle_entity);

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kOtherLicensePlate), _, _, _, _))
        .WillOnce(RunOnceCallbackRepeatedly<4>(kDeclineBubble, std::nullopt,
                                               kDeclineUIContext));
    EXPECT_CALL(check, Call);
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .WillOnce(RunOnceCallback<4>(kDeclineBubble, std::nullopt,
                                     kDeclineUIContext));
  }

  std::unique_ptr<FormStructure> submitted_form_entity_with_default_plate =
      CreateVehicleForm();
  ASSERT_TRUE(
      manager().OnFormSubmitted(*submitted_form_entity_with_default_plate,
                                /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  ASSERT_TRUE(
      manager().OnFormSubmitted(*submitted_form_entity_with_default_plate,
                                /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  // Note that this leads to a regular save prompt, however it is counted
  // towards the same strike database.
  std::unique_ptr<FormStructure> submitted_form_entity_with_other_plate =
      CreateVehicleForm(kOtherLicensePlate);
  ASSERT_TRUE(manager().OnFormSubmitted(*submitted_form_entity_with_other_plate,
                                        /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // The fourth attempt is ignored.
  EXPECT_FALSE(
      manager().OnFormSubmitted(*submitted_form_entity_with_default_plate,
                                /*ukm_source_id=*/{}, /*allow_prompt=*/true));
  check.Call();

  // But submitting on a different page leads to a prompt.
  std::unique_ptr<FormStructure> other_domain_form =
      CreateVehicleForm(kDefaultLicensePlate, "https://other.com");
  EXPECT_TRUE(manager().OnFormSubmitted(*other_domain_form,
                                        /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// Tests that accepting a migration prompt for an entity resets the strike
// counter for that entity type.
TEST_F(AutofillAiManagerImportFormTest, AcceptingMigrationResetsStrikesPerUrl) {
  EntityInstance local_vehicle_entity_default_plate =
      GetVehicleEntityInstanceWithRandomGuid(
          {.name = kDefaultVehicleOwner, .plate = kDefaultLicensePlate});
  EntityInstance local_vehicle_entity_other_plate =
      GetVehicleEntityInstanceWithRandomGuid(
          {.name = kDefaultVehicleOwner, .plate = kOtherLicensePlate});
  AddOrUpdateEntityInstance(local_vehicle_entity_default_plate);
  AddOrUpdateEntityInstance(local_vehicle_entity_other_plate);
  MockFunction<void()> check;
  {
    InSequence s;
    // First, we expect to see two migration attempts for a vehicle.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    EXPECT_CALL(check, Call);

    // We accept the next migration prompt for a vehicle form.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));

    // We now get two more vehicle migration prompts because vehicle strikes
    // were reset.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kOtherLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
  }

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  check.Call();

  // This one will be accepted.
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // Now attempt to show more dialogs.
  std::unique_ptr<FormStructure> other_plate_form =
      CreateVehicleForm(kOtherLicensePlate);
  EXPECT_TRUE(manager().OnFormSubmitted(*other_plate_form,
                                        /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(*other_plate_form,
                                        /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// Tests that accepting a migration prompt for an entity resets the strike
// counter for the strike key attributes of that entity.
TEST_F(AutofillAiManagerImportFormTest,
       AcceptingMigrationResetsStrikesPerAttribute) {
  EntityInstance local_vehicle_entity_default_plate =
      GetVehicleEntityInstanceWithRandomGuid(
          {.name = kDefaultVehicleOwner, .plate = kDefaultLicensePlate});
  AddOrUpdateEntityInstance(local_vehicle_entity_default_plate);
  {
    InSequence s;
    // First, we expect to see two migration attempts for a vehicle.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
    // We accept the next migration prompt for a vehicle form.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));

    // We now get more prompts for the same vehicle license plate again.
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    VehicleWithLicensePlate(kDefaultLicensePlate), _, _, _, _))
        .Times(2)
        .WillRepeatedly(RunOnceCallbackRepeatedly<4>(
            kDeclineBubble, std::nullopt, kDeclineUIContext));
  }

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // This one will be accepted.
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// Test that disabling the property for, say, identity-related entities
// suppresses import.
TEST_F(AutofillAiManagerImportFormTest,
       DoNotImportIfPrefForEntityGroupDisabled) {
  using enum AttributeTypeName;
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, DRIVERS_LICENSE_NUMBER});
  EntityInstance entity = test::GetDriversLicenseEntityInstance();
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"1234321");

  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call("pref disabled"));
    EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
    EXPECT_CALL(check, Call("pref enabled"));
    EXPECT_CALL(autofill_client(), ShowEntityImportBubble);
  }

  autofill_client().GetPrefs()->SetBoolean(
      prefs::kAutofillAiIdentityEntitiesEnabled, false);
  check.Call("pref disabled");
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));

  autofill_client().GetPrefs()->SetBoolean(
      prefs::kAutofillAiIdentityEntitiesEnabled, true);
  check.Call("pref enabled");
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

TEST_F(AutofillAiManagerImportFormTest,
       EntityContainsRequiredAttributes_ShowPromptAndAccept) {
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PHONE_HOME_WHOLE_NUMBER});
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"1234321");

  std::optional<EntityInstance> new_entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&new_entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));
  EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
      .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  // This is a save bubble, `old_entity` should not exist.
  EXPECT_FALSE(old_entity.has_value());
  EXPECT_EQ(new_entity->record_type(),
            EntityInstance::RecordType::kServerWallet);

  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);
  // Tests that the expected entity was saved.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  const EntityInstance& saved_entity = *saved_entities.begin();
  EXPECT_EQ(saved_entity, MaskEntityInstance(*new_entity));
  EXPECT_EQ(GetValueFromEntityForAttributeTypeName(
                saved_entity, AttributeTypeName::kPassportName,
                /*app_locale=*/base::i18n::GetKnownLanguageTag("und")),
            u"Jon Doe");
  EXPECT_EQ(GetValueFromEntityForAttributeTypeName(
                saved_entity, AttributeTypeName::kPassportNumber,
                /*app_locale=*/base::i18n::GetKnownLanguageTag("und")),
            u"4321");
}

TEST_F(AutofillAiManagerImportFormTest,
       EntityContainsRequiredAttributes_ShowPromptAndDecline) {
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PHONE_HOME_WHOLE_NUMBER});
  // Set the filled values to be the same as the ones already stored.
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"1234321");

  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(MoveArg<4>(&save_callback));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // Decline the bubble.
  std::move(save_callback).Run(kDeclineBubble, std::nullopt, kDeclineUIContext);
  // Tests that the no entity was saved.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  EXPECT_EQ(saved_entities.size(), 0u);
}

TEST_F(AutofillAiManagerImportFormTest,
       EntityDoesNotContainRequiredAttributes_DoNotShowPrompt) {
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({PASSPORT_ISSUING_COUNTRY, NAME_FULL});
  // Set the filled values to be the same as the ones already stored.
  form->field(0)->set_value(u"Germany");
  form->field(1)->set_value(u"1234321");

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));

  // Tests that no entity was saved.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  EXPECT_EQ(saved_entities.size(), 0u);
}

// In this test, we simulate the user submitting a form with data that is
// already contained in one of the entities.
TEST_F(AutofillAiManagerImportFormTest, EntityAlreadyStored_DoNotShowPrompt) {
  using enum AttributeTypeName;
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, DRIVERS_LICENSE_NUMBER});
  EntityInstance entity =
      MaskEntityInstance(test::GetDriversLicenseEntityInstance(
          {.record_type = EntityInstance::RecordType::kServerWallet}));
  // Set the filled values to be the same as the ones already stored.
  form->field(0)->set_value(
      GetValueFromEntity(entity, AttributeType(kDriversLicenseName)));
  form->field(1)->set_value(
      GetValueFromEntity(entity, AttributeType(kDriversLicenseNumber)));
  AddOrUpdateEntityInstance(entity);

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));

  // Tests that no entity was saved.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  EXPECT_EQ(saved_entities.size(), 1u);
}

TEST_F(AutofillAiManagerImportFormTest, NewEntity_ShowPromptAndAccept) {
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PHONE_HOME_WHOLE_NUMBER});
  EntityInstance existing_entity = MaskEntityInstance(GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kServerWallet}));
  AddOrUpdateEntityInstance(existing_entity);
  // Set the filled values to be different to the ones already stored.
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"1234321");

  std::optional<EntityInstance> entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));
  EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
      .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  // This is a save bubble, `old_entity` should not exist.
  EXPECT_FALSE(old_entity.has_value());

  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);
  // Tests that the expected entity was saved.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 2u);
  EntityInstance saved_entity = *saved_entities.begin();
  if (saved_entity == existing_entity) {
    saved_entity = *(saved_entities.begin() + 1);
  }
  EXPECT_EQ(saved_entity, MaskEntityInstance(*entity));
  EXPECT_EQ(GetValueFromEntityForAttributeTypeName(
                saved_entity, AttributeTypeName::kPassportName,
                /*app_locale=*/base::i18n::GetKnownLanguageTag("und")),
            u"Jon Doe");
  EXPECT_EQ(GetValueFromEntityForAttributeTypeName(
                saved_entity, AttributeTypeName::kPassportNumber,
                /*app_locale=*/base::i18n::GetKnownLanguageTag("und")),
            u"4321");
}

TEST_F(AutofillAiManagerImportFormTest, NewEntity_ShowPromptAndAcceptEdits) {
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, PASSPORT_NUMBER, PHONE_HOME_WHOLE_NUMBER});
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"1234321");

  std::optional<EntityInstance> entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  // This is a save bubble, `old_entity` should not exist.
  EXPECT_FALSE(old_entity.has_value());

  // Pass an entity updated by the user from the save/update prompt.
  EntityInstance edited_entity =
      GetPassportEntityInstance({.name = u"Bob Doe", .number = u"09876543"});

  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, edited_entity, kAcceptUIContext);
  // Tests that the expected entity was saved.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EntityInstance saved_entity = *saved_entities.begin();
  EXPECT_EQ(saved_entity, edited_entity);
}

// If the new entity to be saved is a walletable entity type, it should lead to
// an entity that is stored in the server.
TEST_F(AutofillAiManagerImportFormTest,
       WalletableEntity_Save_RecordType_Server) {
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, VEHICLE_VIN});
  form->field(0)->set_value(u"Jon Doe");
  form->field(1)->set_value(u"1234321");

  std::optional<EntityInstance> new_entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&new_entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  // This is a save bubble, `old_entity` should not exist.
  EXPECT_FALSE(old_entity.has_value());
  EXPECT_EQ(new_entity->record_type(),
            EntityInstance::RecordType::kServerWallet);
}

// Tests that a passport can be saved to the Wallet.
TEST_F(AutofillAiManagerImportFormTest, PassportSaveToWallet) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  std::unique_ptr<FormStructure> form = CreatePassportForm();

  //  Keep the entity outside the scope to ensure that its lifetime is long
  //  enough for the duration of the test.
  std::optional<EntityInstance> entity_to_save;
  {
    InSequence s;

    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    HasRecordType(EntityInstance::RecordType::kServerWallet),
                    Eq(std::nullopt), false, _, _))
        .WillOnce(DoAll(
            SaveArg<0>(&entity_to_save),
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext)));
    EXPECT_CALL(wallet_manager(),
                SaveWalletEntityInstance(Eq(ByRef(entity_to_save)), _, _))
        .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));
    EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
  }

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(entity_to_save.has_value());
  EXPECT_THAT(GetEntityInstances(),
              ElementsAre(MaskEntityInstance(*entity_to_save)));
}

// Tests that consent is logged when saving a private pass to Wallet.
TEST_F(AutofillAiManagerImportFormTest, PassportSaveToWalletConsent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAutofillAiWalletPrivatePasses,
       wallet::features::kWalletApiPrivatePassesConsent},
      {});

  // Capture details of the consent that are logged.
  consent_auditor::ConsentAuditor::SessionId session_id_consent_auditor;
  consent_auditor::ConsentAuditor::SessionId session_id_api_call;
  sync_pb::UserConsentTypes::WalletPrivatePassConsent consent;

  {
    InSequence s;
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    HasRecordType(EntityInstance::RecordType::kServerWallet),
                    Eq(std::nullopt), false, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));
    EXPECT_CALL(consent_auditor(), RecordWalletPrivatePassConsent)
        .WillOnce(DoAll(SaveArg<1>(&session_id_consent_auditor),
                        SaveArg<2>(&consent)));
    EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
        .WillOnce(DoAll(SaveArg<1>(&session_id_api_call),
                        WithArgs<0, 2>(ReplyWithMaskedEntity())));
    EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
  }

  std::unique_ptr<FormStructure> form = CreatePassportForm();
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // Expect that the consent details are populated correctly and that the same
  // session ID passed to the ConsentAuditor is passed to the Upsert call.
  EXPECT_EQ(session_id_consent_auditor, session_id_api_call);
  sync_pb::UserConsentTypes::WalletPrivatePassConsent expected_consent;
  expected_consent.mutable_description_grd_ids()->Add(
      kAcceptUIContext.accepted_consent_string_ids.begin(),
      kAcceptUIContext.accepted_consent_string_ids.end());
  expected_consent.set_confirmation_grd_id(
      *kAcceptUIContext.accept_button_string_id);
  EXPECT_THAT(consent, base::test::EqualsProto(expected_consent));
}

// Tests that when consent logging is disabled, saving still works.
TEST_F(AutofillAiManagerImportFormTest, PassportSaveToWalletConsentDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAutofillAiWalletPrivatePasses},
      {wallet::features::kWalletApiPrivatePassesConsent});
  {
    InSequence s;
    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    HasRecordType(EntityInstance::RecordType::kServerWallet),
                    Eq(std::nullopt), false, _, _))
        .WillOnce(
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext));
    EXPECT_CALL(consent_auditor(), RecordWalletPrivatePassConsent).Times(0);
    EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance)
        .WillOnce(WithArgs<0, 2>(ReplyWithMaskedEntity()));
    EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
  }
  std::unique_ptr<FormStructure> form = CreatePassportForm();
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// Tests that if saving a passport to the Wallet fails, it is saved locally
// instead.
TEST_F(AutofillAiManagerImportFormTest, PassportSaveToWalletFails) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  std::unique_ptr<FormStructure> form = CreatePassportForm();

  //  Keep the entity outside the scope to ensure that its lifetime is long
  //  enough for the duration of the test.
  std::optional<EntityInstance> entity_to_save;
  {
    InSequence s;

    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    HasRecordType(EntityInstance::RecordType::kServerWallet),
                    Eq(std::nullopt), false, _, _))
        .WillOnce(DoAll(
            SaveArg<0>(&entity_to_save),
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext)));
    EXPECT_CALL(wallet_manager(),
                SaveWalletEntityInstance(Eq(ByRef(entity_to_save)), _, _))
        .WillOnce(RunOnceCallback<2>(std::nullopt));
    EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
    EXPECT_CALL(autofill_client(), ShowAutofillAiLocalSaveNotification());
  }

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(entity_to_save.has_value());
  EXPECT_THAT(GetEntityInstances(),
              ElementsAre(entity_to_save->CopyWithNewRecordType(
                  EntityInstance::RecordType::kLocal)));
}

// Tests that a passport can be updated to the Wallet.
TEST_F(AutofillAiManagerImportFormTest, PassportUpdateToWallet) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  EntityInstance existing_entity = MaskEntityInstance(GetPassportEntityInstance(
      {.name = u"Sophie",
       .number = u"5678",
       .record_type = EntityInstance::RecordType::kServerWallet}));
  AddOrUpdateEntityInstance(existing_entity);

  std::unique_ptr<FormStructure> form =
      CreatePassportForm(/*passport_number=*/u"12345678");
  form->field(0)->set_value(u"Linus");

  //  Keep the entity outside the scope to ensure that its lifetime is long
  //  enough for the duration of the test.
  std::optional<EntityInstance> entity_to_update;
  {
    InSequence s;

    EXPECT_CALL(autofill_client(),
                ShowEntityImportBubble(
                    HasRecordType(EntityInstance::RecordType::kServerWallet),
                    Eq(existing_entity), false, _, _))
        .WillOnce(DoAll(
            SaveArg<0>(&entity_to_update),
            RunOnceCallback<4>(kAcceptBubble, std::nullopt, kAcceptUIContext)));
    EXPECT_CALL(wallet_manager(),
                UpdateWalletEntityInstance(Eq(ByRef(entity_to_update)), _))
        .WillOnce(WithArgs<0, 1>(ReplyWithMaskedEntity()));
    EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
  }

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(entity_to_update.has_value());
  EXPECT_THAT(GetEntityInstances(),
              ElementsAre(MaskEntityInstance(*entity_to_update)));
}

// This test ensures that no save prompt is shown for an entity type
// that has no import constraints.
TEST_F(AutofillAiManagerImportFormTest,
       NewEntity_DoNotShowSavePromptWhenEntityTypeHasNoImportConstraints) {
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {FLIGHT_RESERVATION_FLIGHT_NUMBER, FLIGHT_RESERVATION_TICKET_NUMBER,
       FLIGHT_RESERVATION_CONFIRMATION_CODE});
  form->field(0)->set_value(u"1234321");
  form->field(1)->set_value(u"567890");
  form->field(2)->set_value(u"ABC1234");

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

// This test ensures that no update prompt is shown for an entity type
// that has no import constraints.
TEST_F(AutofillAiManagerImportFormTest,
       NewEntity_DoNotShowUpdatePromptWhenEntityTypeHasNoImportConstraints) {
  test::FlightReservationOptions options{
      .flight_number = u"123456",
      .ticket_number = u"567890",
      .confirmation_code = u"ABC1234",
  };
  EntityInstance entity = test::GetFlightReservationEntityInstance(options);
  AddOrUpdateEntityInstance(entity);
  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {FLIGHT_RESERVATION_FLIGHT_NUMBER, FLIGHT_RESERVATION_TICKET_NUMBER,
       FLIGHT_RESERVATION_CONFIRMATION_CODE});
  form->field(0)->set_value(options.flight_number);
  form->field(1)->set_value(options.ticket_number);
  form->field(2)->set_value(u"differentCode");

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

TEST_F(AutofillAiManagerImportFormTest, UpdateEntity_NewInfo) {
  using enum AttributeTypeName;
  // The submitted form will have expiration date info.
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({PASSPORT_NUMBER, PASSPORT_EXPIRATION_DATE});

  // The current entity however does not.
  EntityInstance existing_entity_without_expiry_dates =
      MaskEntityInstance(GetPassportEntityInstance(
          {.expiry_date = nullptr,
           .record_type = EntityInstance::RecordType::kServerWallet}));
  AddOrUpdateEntityInstance(existing_entity_without_expiry_dates);

  // Set the filled values to be the same as the ones already stored in the
  // existing entity, and also fill the expiry date.
  form->field(0)->set_value(GetValueFromEntity(
      existing_entity_without_expiry_dates, AttributeType(kPassportNumber)));
  form->field(1)->set_value(u"01/02/20");
  form->field(1)->set_format_string_unless_overruled(
      AutofillFormatString(u"DD/MM/YY", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  std::optional<EntityInstance> new_entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&new_entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));
  EXPECT_CALL(wallet_manager(), UpdateWalletEntityInstance)
      .WillOnce(WithArgs<0, 1>(ReplyWithMaskedEntity()));

  // An update bubble should be shown.
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(old_entity.has_value());
  ASSERT_EQ(new_entity->record_type(),
            EntityInstance::RecordType::kServerWallet);
  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  // Only one entity should exist, as it was updated.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  const EntityInstance& saved_entity = saved_entities.front();

  EXPECT_EQ(*old_entity, existing_entity_without_expiry_dates);
  EXPECT_EQ(MaskEntityInstance(*new_entity), saved_entity);
  EXPECT_EQ(saved_entity.guid(), old_entity->guid());
  // The new expiry date information should be added accordingly.
  EXPECT_EQ(GetValueFromEntityForAttributeTypeName(
                saved_entity, AttributeTypeName::kPassportExpirationDate,
                /*app_locale=*/base::i18n::GetKnownLanguageTag("und")),
            u"2020-02-01");
}

// If the entity to be updated is a walletable entity type, it should lead to an
// entity that is stored in the server, even if the original entity is stored
// locally. Prior to private passes support, expect an update prompt.
// TODO(crbug.com/449694495): Remove once private passes are launched.
TEST_F(AutofillAiManagerImportFormTest,
       WalletableEntity_UpdateAndMigrateLegacy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiWalletPrivatePasses);
  using enum AttributeTypeName;
  // The submitted form will have license plate info.
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({VEHICLE_VIN, VEHICLE_LICENSE_PLATE});

  // The current entity however does not.
  EntityInstance existing_entity_without_license_plate =
      GetVehicleEntityInstance({.plate = nullptr});
  AddOrUpdateEntityInstance(existing_entity_without_license_plate);

  // Set the filled values to be the same as the ones already stored in the
  // existing entity, and also fill the expiry date.
  form->field(0)->set_value(GetValueFromEntity(
      existing_entity_without_license_plate, AttributeType(kVehicleVin)));
  form->field(1)->set_value(u"12345");

  std::optional<EntityInstance> new_entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&new_entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));

  // An update bubble should be shown.
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(old_entity.has_value());
  ASSERT_EQ(existing_entity_without_license_plate, *old_entity);
  ASSERT_EQ(old_entity->record_type(), EntityInstance::RecordType::kLocal);
  EXPECT_EQ(new_entity->record_type(),
            EntityInstance::RecordType::kServerWallet);
  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);
  EXPECT_THAT(GetEntityInstances(), testing::UnorderedElementsAre(new_entity));
}

// If the entity to be updated is a walletable entity type, it should lead to a
// entity that is stored in the server, even if the original entity is stored
// locally. When private passes support is enabled, expect a migration prompt.
TEST_F(AutofillAiManagerImportFormTest, WalletableEntity_UpdateAndMigrate) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  using enum AttributeTypeName;
  // The submitted form will have license plate info.
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({VEHICLE_VIN, VEHICLE_LICENSE_PLATE});

  // The current entity however does not.
  EntityInstance existing_entity_without_license_plate =
      GetVehicleEntityInstance({.plate = nullptr});
  AddOrUpdateEntityInstance(existing_entity_without_license_plate);

  // Set the filled values to be the same as the ones already stored in the
  // existing entity, and also fill the expiry date.
  form->field(0)->set_value(GetValueFromEntity(
      existing_entity_without_license_plate, AttributeType(kVehicleVin)));
  form->field(1)->set_value(u"12345");

  std::optional<EntityInstance> new_entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&new_entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));

  // A migration bubble should be shown.
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_FALSE(old_entity.has_value());
  EXPECT_EQ(new_entity->record_type(),
            EntityInstance::RecordType::kServerWallet);
  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);
  EXPECT_THAT(GetEntityInstances(), testing::UnorderedElementsAre(new_entity));
}

// If the original entity is stored in the server but the updated entity is a
// local entity, no update prompt should happen. This could happen if the user
// has an original server entity but then opts out of the feature. In this
// scenario only local entities are created, however update prompts should not
// move a server entity to a local entity.
TEST_F(AutofillAiManagerImportFormTest,
       WalletableEntity_Update_RecordType_ServerToLocal_DoNotOfferUpdate) {
  using enum AttributeTypeName;
  // The submitted form will have license plate info.
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({VEHICLE_VIN, VEHICLE_LICENSE_PLATE});

  // The current entity however does not.
  EntityInstance existing_entity_without_license_plate =
      GetVehicleEntityInstance(
          {.plate = nullptr,
           .record_type = EntityInstance::RecordType::kServerWallet});
  AddOrUpdateEntityInstance(existing_entity_without_license_plate);

  // Set the filled values to be the same as the ones already stored in the
  // existing entity, and also fill the expiry date.
  form->field(0)->set_value(GetValueFromEntity(
      existing_entity_without_license_plate, AttributeType(kVehicleVin)));
  form->field(1)->set_value(u"12345");

  // Disable the wallet feature.
  autofill_client().GetSyncService()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPayments, false);

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  ASSERT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

TEST_F(AutofillAiManagerImportFormTest, UpdateEntity_UpdateInfo) {
  using enum AttributeTypeName;
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({PASSPORT_NUMBER, PASSPORT_EXPIRATION_DATE});
  EntityInstance existing_entity = MaskEntityInstance(GetPassportEntityInstance(
      {.expiry_date = u"2019-01-02",
       .record_type = EntityInstance::RecordType::kServerWallet}));
  AddOrUpdateEntityInstance(existing_entity);

  // Set the filled values to be the same as the ones already stored in the
  // existing entity, and also fill the expiry date.
  form->field(0)->set_value(
      GetValueFromEntity(existing_entity, AttributeType(kPassportNumber)));
  // Set a new expiry date value, different from the one currently stored.
  form->field(1)->set_value(u"01/02/20");
  form->field(1)->set_format_string_unless_overruled(
      AutofillFormatString(u"DD/MM/YY", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  std::optional<EntityInstance> new_entity;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&new_entity), SaveArg<1>(&old_entity),
                      MoveArg<4>(&save_callback)));
  EXPECT_CALL(wallet_manager(), UpdateWalletEntityInstance)
      .WillOnce(WithArgs<0, 1>(ReplyWithMaskedEntity()));

  // An update bubble should be shown.
  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_TRUE(old_entity.has_value());
  // Accept the bubble.
  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  // Only one entity should exist, as it was updated.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  const EntityInstance& saved_entity = saved_entities.front();

  EXPECT_EQ(*old_entity, existing_entity);
  EXPECT_EQ(MaskEntityInstance(*new_entity), saved_entity);
  EXPECT_EQ(saved_entity.guid(), old_entity->guid());
  // The expiry date information should be updated accordingly.
  EXPECT_EQ(GetValueFromEntityForAttributeTypeName(
                saved_entity, AttributeTypeName::kPassportExpirationDate,
                /*app_locale=*/base::i18n::GetKnownLanguageTag("und")),
            u"2020-02-01");
}

TEST_F(AutofillAiManagerImportFormTest,
       UpdateEntity_DoNotShowPromptWhenEntityInstanceIsReadOnly) {
  // The submitted form will have issue date info.
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, PASSPORT_NUMBER, PASSPORT_ISSUE_DATE});

  // The current entity however does not, but is read only.
  EntityInstance existing_entity_without_issue_date =
      MaskEntityInstance(GetPassportEntityInstance({
          .issue_date = nullptr,
          .record_type = EntityInstance::RecordType::kServerWallet,
          .are_attributes_read_only =
              EntityInstance::AreAttributesReadOnly(true),
      }));
  AddOrUpdateEntityInstance(existing_entity_without_issue_date);

  // Set the filled values to be the same as the ones already stored in the
  // existing entity, also fill the issue and expiry dates.
  form->field(0)->set_value(
      GetValueFromEntity(existing_entity_without_issue_date,
                         AttributeType(AttributeTypeName::kPassportName)));
  form->field(1)->set_value(
      GetValueFromEntity(existing_entity_without_issue_date,
                         AttributeType(AttributeTypeName::kPassportNumber)));
  // Issue date.
  form->field(2)->set_value(u"01/02/16");
  form->field(2)->set_format_string_unless_overruled(
      AutofillFormatString(u"DD/MM/YY", FormatString_Type_DATE),
      AutofillFormatStringSource::kServer);

  // Since the current entity instance is read only, no prompt should be shown.
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

TEST_F(AutofillAiManagerImportFormTest, PromptSuppressionMetric) {
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({DRIVERS_LICENSE_NUMBER, VEHICLE_VIN, VEHICLE_YEAR});

  EntityInstance vehicle = GetVehicleEntityInstance(
      {.number = u"987654",
       .year = u"",
       .record_type = EntityInstance::RecordType::kServerWallet});
  // Clear vehicle year information so that we can simulate an update prompt
  // later at submission time.
  AddOrUpdateEntityInstance(vehicle);

  // This should create a save prompt for the driver's license.
  form->field(0)->set_value(u"123456");

  // this should create an update prompt for the vehicle.
  form->field(1)->set_value(
      vehicle.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(u"2025");

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  // Expect that the save prompt for the driver's license was shown and
  // consequently suppressed the update prompt for the vehicle.
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppression.SavePrompt.DriversLicense", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppression.UpdatePrompt.Vehicle", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.SavePrompt.DriversLicense",
      AutofillAiPromptSuppressionCause::kNotSuppressed, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.SavePrompt.AllEntities",
      AutofillAiPromptSuppressionCause::kNotSuppressed, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.UpdatePrompt.Vehicle",
      AutofillAiPromptSuppressionCause::kSuppressedByAutofillAiPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.UpdatePrompt.AllEntities",
      AutofillAiPromptSuppressionCause::kSuppressedByAutofillAiPrompt, 1);
}

// Tests that when `allow_prompt` is false, all qualifying entity import
// candidates are recorded as suppressed: the highest-priority candidate records
// suppression by a higher-priority prompt and remaining candidates record
// suppression by another Autofill AI prompt, with no import bubble shown.
TEST_F(AutofillAiManagerImportFormTest,
       PromptSuppressionMetric_AllowPromptFalse) {
  std::unique_ptr<FormStructure> form =
      CreateFormStructure({DRIVERS_LICENSE_NUMBER, VEHICLE_VIN, VEHICLE_YEAR});

  EntityInstance vehicle = GetVehicleEntityInstance(
      {.number = u"987654",
       .year = u"",
       .record_type = EntityInstance::RecordType::kServerWallet});
  // Clear vehicle year information so that it qualifies for an update prompt at
  // submission time.
  AddOrUpdateEntityInstance(vehicle);

  // Qualifies for a save prompt for the driver's license.
  form->field(0)->set_value(u"123456");

  // Qualifies for an update prompt for the vehicle.
  form->field(1)->set_value(
      vehicle.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(u"2025");

  base::HistogramTester histogram_tester;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/false));

  // Both candidates are recorded as suppressed in the boolean metric; the
  // cause metric attributes the first to the higher-priority prompt and the
  // second to the first Autofill AI prompt.
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppression.SavePrompt.DriversLicense", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppression.UpdatePrompt.Vehicle", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.SavePrompt.DriversLicense",
      AutofillAiPromptSuppressionCause::kSuppressedByHigherPriorityPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.SavePrompt.AllEntities",
      AutofillAiPromptSuppressionCause::kSuppressedByHigherPriorityPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.UpdatePrompt.Vehicle",
      AutofillAiPromptSuppressionCause::kSuppressedByAutofillAiPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.UpdatePrompt.AllEntities",
      AutofillAiPromptSuppressionCause::kSuppressedByAutofillAiPrompt, 1);
}

// Tests that when `allow_prompt` is false, `OnFormSubmitted` suppresses entity
// import prompts while still recording submission key, funnel, and
// `PromptSuppression` metrics.
TEST_F(AutofillAiManagerImportFormTest,
       OnFormSubmitted_AllowPromptFalse_DoesNotShowBubbleButRecordsMetrics) {
  std::unique_ptr<FormStructure> form = CreatePassportForm();
  manager().UpdateLoggerReadinessData(*form);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/false));

  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingReadiness.Passport", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Funnel.Submitted.ReadinessAfterEligibility.Passport", false,
      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppression.SavePrompt.Passport", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.SavePrompt.Passport",
      AutofillAiPromptSuppressionCause::kSuppressedByHigherPriorityPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PromptSuppressionWithCause.SavePrompt.AllEntities",
      AutofillAiPromptSuppressionCause::kSuppressedByHigherPriorityPrompt, 1);
}

TEST_F(AutofillAiManagerImportFormTest,
       SavePublicPassToWalletFallbackToLocalIfIneligible) {
  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  std::optional<EntityInstance> entity_to_save;
  AutofillClient::EntityImportPromptResultCallback save_callback;

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&entity_to_save), MoveArg<4>(&save_callback)));

  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_EQ(entity_to_save->record_type(),
            EntityInstance::RecordType::kServerWallet);

  // Simulate toggling off Payments Sync while bubble is open.
  autofill_client().GetSyncService()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPayments, false);

  EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
  EXPECT_CALL(autofill_client(), ShowAutofillAiLocalSaveNotification());
  EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance).Times(0);

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  // Verify it fell back to local storage.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kLocal);
}

TEST_F(AutofillAiManagerImportFormTest,
       SavePrivatePassToWalletFallbackToLocalIfIneligible) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};

  std::unique_ptr<FormStructure> form = CreatePassportForm();
  std::optional<EntityInstance> entity_to_save;
  AutofillClient::EntityImportPromptResultCallback save_callback;

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&entity_to_save), MoveArg<4>(&save_callback)));

  ASSERT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_EQ(entity_to_save->record_type(),
            EntityInstance::RecordType::kServerWallet);

  // Simulate toggling off Payments Sync while bubble is open.
  autofill_client().GetSyncService()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPayments, false);

  EXPECT_CALL(autofill_client(), CloseEntityImportBubble());
  EXPECT_CALL(autofill_client(), ShowAutofillAiLocalSaveNotification());
  EXPECT_CALL(wallet_manager(), SaveWalletEntityInstance).Times(0);

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  // Verify it fell back to local storage.
  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kLocal);
}

// Tests that when saving an eligible public pass to Google Wallet,
// `GetDetailsForUpsertPass` is called and its legal message lines are forwarded
// to `ShowEntityImportBubble`. Also tests that accepting the bubble saves the
// entity as `kServerWallet` with `legal_message_token`.
TEST_F(AutofillAiManagerImportFormTest,
       EligibleWalletPass_RetrievesDetailsAndShowsBubble) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};
  base::HistogramTester histogram_tester;

  std::unique_ptr<FormStructure> form = CreateVehicleForm();

  LegalMessageLines expected_notice;
  expected_notice.emplace_back();
  WalletPassAccessManager::GetDetailsForUpsertPassResponse expected_details{
      .legal_message_lines = expected_notice,
      .legal_message_token = "test_legal_message_token",
      .user_eligibility = WalletPassAccessManager::UserEligibility::kEligible};

  EXPECT_CALL(wallet_manager(),
              GetDetailsForUpsertPass(EntityType(EntityTypeName::kVehicle), _))
      .WillOnce(base::test::RunOnceCallback<1>(expected_details));

  LegalMessageLines actual_notice;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kServerWallet),
                  Eq(std::nullopt), /*save_is_synchronous=*/true, _, _))
      .WillOnce(DoAll(SaveArg<3>(&actual_notice), MoveArg<4>(&save_callback)));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_EQ(actual_notice, expected_notice);

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kServerWallet);
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Ai.WalletNotice.Save.Funnel"),
      BucketsAre(
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails, 1),
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchSuccess,
              1),
          base::Bucket(AutofillAiWalletNoticeFunnelEvents::kEntitySaved, 1)));
}

// Tests that declining the save bubble after retrieving legal disclosure
// details logs `kEntityNotSaved`.
TEST_F(AutofillAiManagerImportFormTest,
       EligibleWalletPass_Declined_LogsEntityNotSaved) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};
  base::HistogramTester histogram_tester;

  std::unique_ptr<FormStructure> form = CreateVehicleForm();

  LegalMessageLines expected_notice;
  expected_notice.emplace_back();
  WalletPassAccessManager::GetDetailsForUpsertPassResponse expected_details{
      .legal_message_lines = expected_notice,
      .legal_message_token = "test_legal_message_token",
      .user_eligibility = WalletPassAccessManager::UserEligibility::kEligible};

  EXPECT_CALL(wallet_manager(),
              GetDetailsForUpsertPass(EntityType(EntityTypeName::kVehicle), _))
      .WillOnce(RunOnceCallback<1>(expected_details));

  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kServerWallet),
                  Eq(std::nullopt), /*save_is_synchronous=*/true, _, _))
      .WillOnce(
          RunOnceCallback<4>(kDeclineBubble, std::nullopt, kDeclineUIContext));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Ai.WalletNotice.Save.Funnel"),
      BucketsAre(
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails, 1),
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchSuccess,
              1),
          base::Bucket(AutofillAiWalletNoticeFunnelEvents::kEntityNotSaved,
                       1)));
}

// Tests that when `GetDetailsForUpsertPass` returns an empty legal message for
// an eligible user (`kEligible`), the entity falls back to a local save and
// the import bubble is shown with `RecordType::kLocal` and an empty notice.
TEST_F(AutofillAiManagerImportFormTest,
       EligibleWalletPass_EligibleUserWithEmptyLegalMessage_FallsBackToLocal) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};
  base::HistogramTester histogram_tester;

  WalletPassAccessManager::GetDetailsForUpsertPassResponse response_details{
      .legal_message_lines = {},
      .legal_message_token = "test_legal_message_token",
      .user_eligibility = WalletPassAccessManager::UserEligibility::kEligible};

  EXPECT_CALL(wallet_manager(),
              GetDetailsForUpsertPass(EntityType(EntityTypeName::kVehicle), _))
      .WillOnce(base::test::RunOnceCallback<1>(response_details));

  LegalMessageLines actual_notice;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kLocal),
                  Eq(std::nullopt), /*save_is_synchronous=*/true, _, _))
      .WillOnce(DoAll(SaveArg<3>(&actual_notice), MoveArg<4>(&save_callback)));

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_THAT(actual_notice, IsEmpty());

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kLocal);
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Ai.WalletNotice.Save.Funnel"),
      BucketsAre(
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails, 1),
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchError,
              1)));
}

// Tests that when `GetDetailsForUpsertPass` returns an empty legal message
// token for an eligible user (`kEligible`), the entity falls back to a local
// save and the import bubble is shown with `RecordType::kLocal` and an empty
// notice.
TEST_F(
    AutofillAiManagerImportFormTest,
    EligibleWalletPass_EligibleUserWithEmptyLegalMessageToken_FallsBackToLocal) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};
  base::HistogramTester histogram_tester;

  LegalMessageLines notice;
  notice.emplace_back();
  WalletPassAccessManager::GetDetailsForUpsertPassResponse response_details{
      .legal_message_lines = std::move(notice),
      .legal_message_token = "",
      .user_eligibility = WalletPassAccessManager::UserEligibility::kEligible};

  EXPECT_CALL(wallet_manager(),
              GetDetailsForUpsertPass(EntityType(EntityTypeName::kVehicle), _))
      .WillOnce(base::test::RunOnceCallback<1>(response_details));

  LegalMessageLines actual_notice;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kLocal),
                  Eq(std::nullopt), /*save_is_synchronous=*/true, _, _))
      .WillOnce(DoAll(SaveArg<3>(&actual_notice), MoveArg<4>(&save_callback)));

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_THAT(actual_notice, IsEmpty());

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kLocal);
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Ai.WalletNotice.Save.Funnel"),
      BucketsAre(
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails, 1),
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchError,
              1)));
}

// Tests that when `GetDetailsForUpsertPass` returns an empty legal message for
// an ineligible user (`kIneligible`), no fallback happens and the entity is
// saved as `RecordType::kServerWallet` without a notice.
TEST_F(AutofillAiManagerImportFormTest,
       EligibleWalletPass_IneligibleUserWithEmptyLegalMessage_SavesToWallet) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};
  base::HistogramTester histogram_tester;

  WalletPassAccessManager::GetDetailsForUpsertPassResponse response_details{
      .legal_message_lines = {},
      .legal_message_token = "",
      .user_eligibility =
          WalletPassAccessManager::UserEligibility::kIneligible};

  EXPECT_CALL(wallet_manager(),
              GetDetailsForUpsertPass(EntityType(EntityTypeName::kVehicle), _))
      .WillOnce(base::test::RunOnceCallback<1>(response_details));

  LegalMessageLines actual_notice;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kServerWallet),
                  Eq(std::nullopt), /*save_is_synchronous=*/true, _, _))
      .WillOnce(DoAll(SaveArg<3>(&actual_notice), MoveArg<4>(&save_callback)));

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_THAT(actual_notice, IsEmpty());

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kServerWallet);
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Ai.WalletNotice.Save.Funnel"),
      BucketsAre(
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails, 1),
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchSuccess,
              1)));
}

// Tests that when `GetDetailsForUpsertPass` fails, the entity falls back to a
// local save and the import bubble is shown with local record type and an empty
// notice.
TEST_F(AutofillAiManagerImportFormTest,
       EligibleWalletPass_RetrievalFails_FallsBackToLocal) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};
  base::HistogramTester histogram_tester;

  std::unique_ptr<FormStructure> form = CreateVehicleForm();

  EXPECT_CALL(wallet_manager(),
              GetDetailsForUpsertPass(EntityType(EntityTypeName::kVehicle), _))
      .WillOnce(base::test::RunOnceCallback<1>(base::unexpected(
          wallet::WalletHttpClient::WalletRequestError::kGenericError)));

  LegalMessageLines actual_notice;
  AutofillClient::EntityImportPromptResultCallback save_callback;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kLocal),
                  Eq(std::nullopt), /*save_is_synchronous=*/true, _, _))
      .WillOnce(DoAll(SaveArg<3>(&actual_notice), MoveArg<4>(&save_callback)));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_TRUE(actual_notice.empty());

  std::move(save_callback).Run(kAcceptBubble, std::nullopt, kAcceptUIContext);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetEntityInstances().size() == 1u; }));

  base::span<const EntityInstance> saved_entities = GetEntityInstances();
  ASSERT_EQ(saved_entities.size(), 1u);
  EXPECT_EQ(saved_entities[0].record_type(),
            EntityInstance::RecordType::kLocal);
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Ai.WalletNotice.Save.Funnel"),
      BucketsAre(
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails, 1),
          base::Bucket(
              AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchError,
              1)));
}

// Tests that when an entity is not eligible for public pass disclosure (e.g.
// private pass like passport), `GetDetailsForUpsertPass` is not called and
// `ShowEntityImportBubble` receives an empty notice.
TEST_F(AutofillAiManagerImportFormTest,
       IneligibleWalletPass_DoesNotRetrieveDetails) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletDisclosureNoticePublicPass};

  std::unique_ptr<FormStructure> form = CreatePassportForm();

  EXPECT_CALL(wallet_manager(), GetDetailsForUpsertPass).Times(0);

  LegalMessageLines actual_notice;
  EXPECT_CALL(autofill_client(),
              ShowEntityImportBubble(
                  HasRecordType(EntityInstance::RecordType::kServerWallet),
                  Eq(std::nullopt), _, _, _))
      .WillOnce(SaveArg<3>(&actual_notice));

  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  EXPECT_TRUE(actual_notice.empty());
}

class AutofillAiManagerWalletReminderNoticeTest
    : public AutofillAiManagerImportFormTest {
 public:
  AutofillAiManagerWalletReminderNoticeTest() {
    notice_manager_ = SetupMockNoticeManager();
  }

  // The mock notice manager is owned by the `PaymentsAutofillClient`, which is
  // destroyed by the base class' `TearDown()`. Reset the pointer first to avoid
  // leaving a dangling `raw_ptr` behind.
  void TearDown() override {
    notice_manager_ = nullptr;
    AutofillAiManagerImportFormTest::TearDown();
  }

  EntityInstance AddDefaultWalletVehicle() {
    EntityInstance vehicle = GetVehicleEntityInstance(
        {.name = kDefaultVehicleOwner,
         .plate = kDefaultLicensePlate,
         .record_type = EntityInstance::RecordType::kServerWallet});
    AddOrUpdateEntityInstance(vehicle);
    return vehicle;
  }

  // Simulates the user seeing Autofill AI suggestions on `field` and then
  // accepting the suggestion for `entity`. The suggestions-shown event is
  // required: `RecentUserAutofillAiInteractionsForHats` only records accepted
  // suggestions for forms whose suggestions have been shown beforehand.
  void ShowAndAcceptSuggestion(const EntityInstance& entity,
                               const FormStructure& form,
                               const AutofillField& field) {
    manager().OnAutofillAiSuggestionsShown(
        form, field, /*shown_suggestions=*/{}, /*metadata=*/{},
        /*ukm_source_id=*/{},
        /*update_suggestions_callback=*/{});
    manager().OnDidFillSuggestion(entity, form, field, /*filled_fields=*/{},
                                  /*ukm_source_id=*/{});
  }

  MockWalletReminderNoticeManager& notice_manager() { return *notice_manager_; }

 private:
  MockWalletReminderNoticeManager* SetupMockNoticeManager() {
    auto mock_notice_manager =
        std::make_unique<MockWalletReminderNoticeManager>(&autofill_client());
    MockWalletReminderNoticeManager* wallet_reminder_notice_manager =
        mock_notice_manager.get();
    autofill_client()
        .GetPaymentsAutofillClient()
        ->set_wallet_reminder_notice_manager(std::move(mock_notice_manager));
    return wallet_reminder_notice_manager;
  }

  base::test::ScopedFeatureList feature_list_{
      features::kAutofillEnableWalletReminderNoticePublicPass};
  raw_ptr<MockWalletReminderNoticeManager> notice_manager_ = nullptr;
};

// Tests that `MaybeShowWalletReminderNotice()` triggers the wallet reminder
// notice for eligible public passes if it has not been shown before.
TEST_F(AutofillAiManagerWalletReminderNoticeTest,
       MaybeShowWalletReminderNotice_EligiblePublicPass_TriggersNotice) {
  // Save a Wallet public pass (Vehicle) and simulate filling it on the form,
  // which makes the form eligible for the `kWalletPass` reminder notice.
  EntityInstance vehicle_entity = AddDefaultWalletVehicle();
  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  ShowAndAcceptSuggestion(vehicle_entity, *form, *form->field(0));

  ASSERT_EQ(autofill_client().GetWalletReminderNoticeManager(),
            &notice_manager());

  EXPECT_CALL(
      notice_manager(),
      ShowWalletReminderNotice(
          payments::WalletReminderNoticeManager::FlowType::kWalletPass));

  EXPECT_TRUE(manager().MaybeShowWalletReminderNotice(*form));
}

// Tests that the wallet reminder notice is not triggered if the user has
// already acknowledged it previously (indicated by the pref).
TEST_F(AutofillAiManagerWalletReminderNoticeTest,
       MaybeShowWalletReminderNotice_AlreadyAcknowledgedPref_DoesNotTrigger) {
  EntityInstance vehicle_entity = AddDefaultWalletVehicle();
  prefs::SetHasShownWalletReminderNotice(autofill_client().GetPrefs());

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  ShowAndAcceptSuggestion(vehicle_entity, *form, *form->field(0));

  EXPECT_CALL(notice_manager(), ShowWalletReminderNotice).Times(0);

  EXPECT_FALSE(manager().MaybeShowWalletReminderNotice(*form));
}

// Tests that checking the notice on a form with multiple suggestions filled
// where the last accepted entity is an eligible public pass emits
// `kNotShownAlreadyAcknowledgedAccordingToPref` only once when the user has
// already acknowledged the notice.
TEST_F(
    AutofillAiManagerWalletReminderNoticeTest,
    MaybeShowWalletReminderNotice_MultipleEligibleEntitiesAlreadyAcknowledged_LogsOnce) {
  base::HistogramTester histogram_tester;

  EntityInstance vehicle_entity_1 = AddDefaultWalletVehicle();
  EntityInstance vehicle_entity_2 = GetVehicleEntityInstance(
      {.name = u"Second Owner",
       .plate = u"OTHERPLATE",
       .record_type = EntityInstance::RecordType::kServerWallet});
  AddOrUpdateEntityInstance(vehicle_entity_2);

  prefs::SetHasShownWalletReminderNotice(autofill_client().GetPrefs());

  std::unique_ptr<FormStructure> form = CreateFormStructure(
      {NAME_FULL, VEHICLE_LICENSE_PLATE, NAME_FULL, VEHICLE_LICENSE_PLATE});
  form->field(0)->set_value(kDefaultVehicleOwner);
  form->field(1)->set_value(kDefaultLicensePlate);
  form->field(2)->set_value(u"Second Owner");
  form->field(3)->set_value(u"OTHERPLATE");

  ShowAndAcceptSuggestion(vehicle_entity_1, *form, *form->field(0));
  ShowAndAcceptSuggestion(vehicle_entity_2, *form, *form->field(2));

  EXPECT_CALL(notice_manager(), ShowWalletReminderNotice).Times(0);

  EXPECT_FALSE(manager().MaybeShowWalletReminderNotice(*form));

  histogram_tester.ExpectUniqueSample(
      "Autofill.WalletReminderNotice.ShowResult",
      autofill_metrics::WalletReminderNoticeShowResult::
          kNotShownAlreadyAcknowledgedAccordingToPref,
      1);
}

// Tests that private passes (e.g. passport) do not trigger the wallet
// reminder notice because the notice is only applicable to public wallet
// passes.
TEST_F(AutofillAiManagerWalletReminderNoticeTest,
       MaybeShowWalletReminderNotice_PrivatePass_DoesNotTriggerNotice) {
  EntityInstance passport_entity = MaskEntityInstance(GetPassportEntityInstance(
      {.name = u"Jon Doe",
       .number = kDefaultPassportNumber,
       .record_type = EntityInstance::RecordType::kServerWallet}));
  AddOrUpdateEntityInstance(passport_entity);

  std::unique_ptr<FormStructure> form = CreatePassportForm();
  ShowAndAcceptSuggestion(passport_entity, *form, *form->field(0));

  EXPECT_CALL(notice_manager(), ShowWalletReminderNotice).Times(0);

  EXPECT_FALSE(manager().MaybeShowWalletReminderNotice(*form));
}

// Tests that submitting a form matching a local-only saved entity
// (`RecordType::kLocal`) does not trigger the Wallet reminder notice, even when
// Wallet sync/import permissions are enabled.
TEST_F(
    AutofillAiManagerWalletReminderNoticeTest,
    MaybeShowWalletReminderNotice_PublicPass_LocalSavedEntity_DoesNotTriggerNotice) {
  EntityInstance vehicle_entity = GetVehicleEntityInstance(
      {.name = kDefaultVehicleOwner,
       .plate = kDefaultLicensePlate,
       .record_type = EntityInstance::RecordType::kLocal});
  AddOrUpdateEntityInstance(vehicle_entity);

  std::unique_ptr<FormStructure> form = CreateVehicleForm();
  ShowAndAcceptSuggestion(vehicle_entity, *form, *form->field(0));

  EXPECT_CALL(notice_manager(), ShowWalletReminderNotice).Times(0);

  EXPECT_FALSE(manager().MaybeShowWalletReminderNotice(*form));
}

// Tests that submitting a form matching a saved entity without the user
// having filled a suggestion does not trigger the Wallet reminder notice
// (conforming to the PRD requirement that the notice is triggered after
// a fill).
TEST_F(
    AutofillAiManagerWalletReminderNoticeTest,
    MaybeShowWalletReminderNotice_SavedEntityNotFilled_DoesNotTriggerNotice) {
  AddDefaultWalletVehicle();

  EXPECT_CALL(notice_manager(), ShowWalletReminderNotice).Times(0);

  // The form has values matching the saved vehicle, but OnDidFillSuggestion was
  // never called.
  EXPECT_FALSE(manager().MaybeShowWalletReminderNotice(*CreateVehicleForm()));
}

// Tests that when multiple different fields are filled on the same form (e.g.
// field 0 with an eligible public pass and field 1 with a PersonalContext
// entity), only the latest accepted entity is evaluated for the Wallet
// reminder notice. When the latest filled entity is a PersonalContext entity
// (not eligible for the notice), the notice is not shown.
TEST_F(
    AutofillAiManagerWalletReminderNoticeTest,
    MaybeShowWalletReminderNotice_MultipleFieldsFilled_IneligibleLatest_NoNotice) {
  EntityInstance vehicle_entity = AddDefaultWalletVehicle();

  EntityInstance passport_entity = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});
  edm().SetPersonalContextEntitiesForTesting({passport_entity});

  std::unique_ptr<FormStructure> form =
      CreateFormStructure({NAME_FULL, VEHICLE_LICENSE_PLATE, PASSPORT_NUMBER});
  form->field(0)->set_value(kDefaultVehicleOwner);
  form->field(1)->set_value(kDefaultLicensePlate);
  form->field(2)->set_value(GetValueFromEntityForAttributeTypeName(
      passport_entity, AttributeTypeName::kPassportNumber,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("und")));

  // Fill vehicle on field 0, then personal context on field 2.
  ShowAndAcceptSuggestion(vehicle_entity, *form, *form->field(0));
  ShowAndAcceptSuggestion(passport_entity, *form, *form->field(2));

  EXPECT_CALL(notice_manager(), ShowWalletReminderNotice).Times(0);

  EXPECT_FALSE(manager().MaybeShowWalletReminderNotice(*form));
}

// Tests that when multiple different fields are filled on the same form and the
// latest filled entity is an eligible public pass, the Wallet reminder notice
// is triggered.
TEST_F(
    AutofillAiManagerWalletReminderNoticeTest,
    MaybeShowWalletReminderNotice_MultipleFieldsFilled_EligiblePublicPassLatest_TriggersNotice) {
  EntityInstance passport_entity = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});
  edm().SetPersonalContextEntitiesForTesting({passport_entity});

  EntityInstance vehicle_entity = AddDefaultWalletVehicle();

  std::unique_ptr<FormStructure> form =
      CreateFormStructure({PASSPORT_NUMBER, NAME_FULL, VEHICLE_LICENSE_PLATE});
  form->field(0)->set_value(GetValueFromEntityForAttributeTypeName(
      passport_entity, AttributeTypeName::kPassportNumber,
      /*app_locale=*/base::i18n::GetKnownLanguageTag("und")));
  form->field(1)->set_value(kDefaultVehicleOwner);
  form->field(2)->set_value(kDefaultLicensePlate);

  // Fill personal context on field 0, then vehicle on field 1.
  ShowAndAcceptSuggestion(passport_entity, *form, *form->field(0));
  ShowAndAcceptSuggestion(vehicle_entity, *form, *form->field(1));

  EXPECT_CALL(
      notice_manager(),
      ShowWalletReminderNotice(
          payments::WalletReminderNoticeManager::FlowType::kWalletPass));

  EXPECT_TRUE(manager().MaybeShowWalletReminderNotice(*form));
}

class AutofillAiManagerUpstreamTest : public AutofillAiManagerTest {
 public:
  AutofillAiManagerUpstreamTest() = default;

  std::unique_ptr<FormStructure> CreateTestForm() {
    auto form_structure = std::make_unique<FormStructure>(test::GetFormData({
        .fields = {{.role = NAME_FULL},
                   {.role = VEHICLE_VIN},
                   {.role = VEHICLE_LICENSE_PLATE}},
    }));
    test_api(*form_structure)
        .SetFieldTypes({NAME_FULL, VEHICLE_VIN, VEHICLE_LICENSE_PLATE});
    return form_structure;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAutofillAiWalletVehicleRegistration};
};

// Tests that a migration prompt is shown if the user enter data in the form
// that is a subset of some local entity.
TEST_F(AutofillAiManagerUpstreamTest, LocalEntity_ShowsMigrationPrompt) {
  std::unique_ptr<FormStructure> form = CreateTestForm();
  EntityInstance local_entity = GetVehicleEntityInstance();
  AddOrUpdateEntityInstance(local_entity);

  form->field(0)->set_value(
      local_entity.attribute(AttributeType(AttributeTypeName::kVehicleOwner))
          ->GetRawInfo(NAME_FULL));
  form->field(1)->set_value(
      local_entity.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(
      local_entity
          .attribute(AttributeType(AttributeTypeName::kVehiclePlateNumber))
          ->GetRawInfo(VEHICLE_LICENSE_PLATE));

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble);
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// Tests that a migration prompt is not shown for flight reservations.
TEST_F(AutofillAiManagerUpstreamTest,
       LocalFlightReservationEntity_DoNotShowMigrationPrompt) {
  std::unique_ptr<FormStructure> form = CreateTestForm();
  EntityInstance local_entity = test::GetFlightReservationEntityInstance();
  AddOrUpdateEntityInstance(local_entity);

  form->field(0)->set_value(
      local_entity
          .attribute(
              AttributeType(AttributeTypeName::kFlightReservationPassengerName))
          ->GetRawInfo(NAME_FULL));
  form->field(1)->set_value(
      local_entity
          .attribute(
              AttributeType(AttributeTypeName::kFlightReservationTicketNumber))
          ->GetRawInfo(FLIGHT_RESERVATION_TICKET_NUMBER));
  form->field(2)->set_value(
      local_entity
          .attribute(
              AttributeType(AttributeTypeName::kFlightReservationFlightNumber))
          ->GetRawInfo(FLIGHT_RESERVATION_FLIGHT_NUMBER));

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble);
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// This tests check that if more than one migration candidate exists, the one
// that was most recently used is chosen.
TEST_F(AutofillAiManagerUpstreamTest,
       MultipleCandidates_ShowsMigrationPromptForRecentlyUsedEntity) {
  base::Time january_2017 = base::Time::FromSecondsSinceUnixEpoch(1484505871);
  base::Time june_2017 = base::Time::FromSecondsSinceUnixEpoch(1497552271);
  EntityInstance local_entity_1 =
      GetVehicleEntityInstanceWithRandomGuid({.use_date = january_2017});
  EntityInstance local_entity_2 =
      GetVehicleEntityInstanceWithRandomGuid({.use_date = june_2017});
  AddOrUpdateEntityInstance(local_entity_1);
  AddOrUpdateEntityInstance(local_entity_2);

  std::unique_ptr<FormStructure> form = CreateTestForm();
  form->field(0)->set_value(
      local_entity_1.attribute(AttributeType(AttributeTypeName::kVehicleOwner))
          ->GetRawInfo(NAME_FULL));
  form->field(1)->set_value(
      local_entity_1.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(
      local_entity_1
          .attribute(AttributeType(AttributeTypeName::kVehiclePlateNumber))
          ->GetRawInfo(VEHICLE_LICENSE_PLATE));

  std::optional<EntityInstance> entity_to_upstream;
  std::optional<EntityInstance> old_entity;
  AutofillClient::EntityImportPromptResultCallback upstream_callback;
  EXPECT_CALL(autofill_client(), ShowEntityImportBubble)
      .WillOnce(DoAll(SaveArg<0>(&entity_to_upstream), SaveArg<1>(&old_entity),
                      MoveArg<4>(&upstream_callback)));
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
  ASSERT_FALSE(old_entity);
  ASSERT_TRUE(entity_to_upstream);
  // `local_entity_2` was recently used.
  EXPECT_EQ(entity_to_upstream->guid(), local_entity_2.guid());

  // Accept the bubble.
  std::move(upstream_callback)
      .Run(kAcceptBubble, std::nullopt, kAcceptUIContext);
  EXPECT_THAT(GetEntityInstances(), testing::UnorderedElementsAre(
                                        local_entity_1, entity_to_upstream));
}

TEST_F(AutofillAiManagerUpstreamTest, FeatureOff_DoNotShowMigrationPrompt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillAiWalletVehicleRegistration);
  std::unique_ptr<FormStructure> form = CreateTestForm();
  EntityInstance local_entity = GetVehicleEntityInstance();
  AddOrUpdateEntityInstance(local_entity);

  form->field(0)->set_value(
      local_entity.attribute(AttributeType(AttributeTypeName::kVehicleOwner))
          ->GetRawInfo(NAME_FULL));
  form->field(1)->set_value(
      local_entity.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(
      local_entity
          .attribute(AttributeType(AttributeTypeName::kVehiclePlateNumber))
          ->GetRawInfo(VEHICLE_LICENSE_PLATE));

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

// Tests that disabling the pref for, say, travel-related entities suppresses
// the wallet migration prompt.
TEST_F(AutofillAiManagerUpstreamTest,
       PrefForEntityGroupOff_DoNotShowMigrationPrompt) {
  std::unique_ptr<FormStructure> form = CreateTestForm();
  EntityInstance local_entity = GetVehicleEntityInstance();
  AddOrUpdateEntityInstance(local_entity);

  form->field(0)->set_value(
      local_entity.attribute(AttributeType(AttributeTypeName::kVehicleOwner))
          ->GetRawInfo(NAME_FULL));
  form->field(1)->set_value(
      local_entity.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(
      local_entity
          .attribute(AttributeType(AttributeTypeName::kVehiclePlateNumber))
          ->GetRawInfo(VEHICLE_LICENSE_PLATE));

  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call("pref disabled"));
    EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
    EXPECT_CALL(check, Call("pref enabled"));
    EXPECT_CALL(autofill_client(), ShowEntityImportBubble);
  }

  autofill_client().GetPrefs()->SetBoolean(
      prefs::kAutofillAiTravelEntitiesEnabled, false);
  check.Call("pref disabled");
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));

  autofill_client().GetPrefs()->SetBoolean(
      prefs::kAutofillAiTravelEntitiesEnabled, true);
  check.Call("pref enabled");
  EXPECT_TRUE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                        /*allow_prompt=*/true));
}

// Tests that a migration prompt is not shown if the user entered data in the
// form that is a subset of a server entity.
TEST_F(AutofillAiManagerUpstreamTest, ServerEntity_DoNotShowMigrationPrompt) {
  std::unique_ptr<FormStructure> form = CreateTestForm();
  EntityInstance server_entity = GetVehicleEntityInstance(
      {.record_type = EntityInstance::RecordType::kServerWallet});
  AddOrUpdateEntityInstance(server_entity);

  form->field(0)->set_value(
      server_entity.attribute(AttributeType(AttributeTypeName::kVehicleOwner))
          ->GetRawInfo(NAME_FULL));
  form->field(1)->set_value(
      server_entity.attribute(AttributeType(AttributeTypeName::kVehicleVin))
          ->GetRawInfo(VEHICLE_VIN));
  form->field(2)->set_value(
      server_entity
          .attribute(AttributeType(AttributeTypeName::kVehiclePlateNumber))
          ->GetRawInfo(VEHICLE_LICENSE_PLATE));

  EXPECT_CALL(autofill_client(), ShowEntityImportBubble).Times(0);
  EXPECT_FALSE(manager().OnFormSubmitted(*form, /*ukm_source_id=*/{},
                                         /*allow_prompt=*/true));
}

TEST_F(AutofillAiManagerTest, LoadedServerPredictionsToSuggestionsShownTiming) {
  base::HistogramTester histogram_tester;
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  FormStructure form_structure = FormStructure(form);
  AddPredictionsToFormStructure(form_structure, {{PASSPORT_NUMBER}});
  form_structure.set_server_predictions_received_timestamp(
      base::TimeTicks::Now() - base::Seconds(2));

  AddOrUpdateEntityInstance(GetPassportEntityInstance());

  ukm::SourceId ukm_source_id_1 =
      ukm::ConvertToSourceId(1, ukm::SourceIdType::NAVIGATION_ID);
  ukm::SourceId ukm_source_id_2 =
      ukm::ConvertToSourceId(2, ukm::SourceIdType::NAVIGATION_ID);

  Suggestion passport_suggestion(SuggestionType::kFillAutofillAi);
  passport_suggestion.payload =
      Suggestion::AutofillAiPayload(GetPassportEntityInstance().guid());

  // First time showing suggestions on page 1 logs the metric.
  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0), {passport_suggestion},
      /*metadata=*/{}, ukm_source_id_1, /*update_suggestions_callback=*/{});
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToSuggestionsShown",
      1);

  // Second time showing suggestions on page 1 DOES NOT log.
  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0), {passport_suggestion},
      /*metadata=*/{}, ukm_source_id_1, /*update_suggestions_callback=*/{});
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToSuggestionsShown",
      1);

  // Showing suggestions on page 2 LOGS again.
  manager().OnAutofillAiSuggestionsShown(
      form_structure, *form_structure.field(0), {passport_suggestion},
      /*metadata=*/{}, ukm_source_id_2, /*update_suggestions_callback=*/{});
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToSuggestionsShown",
      2);
}

TEST_F(AutofillAiManagerTest, LoadedServerPredictionsToFirstInteractionTiming) {
  base::HistogramTester histogram_tester;
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  FormStructure form_structure = FormStructure(form);
  AddPredictionsToFormStructure(form_structure, {{PASSPORT_NUMBER}});
  form_structure.set_server_predictions_received_timestamp(
      base::TimeTicks::Now() - base::Seconds(2));

  ukm::SourceId ukm_source_id_1 =
      ukm::ConvertToSourceId(1, ukm::SourceIdType::NAVIGATION_ID);
  ukm::SourceId ukm_source_id_2 =
      ukm::ConvertToSourceId(2, ukm::SourceIdType::NAVIGATION_ID);

  // First interaction on page 1 logs the metric.
  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id_1);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToFirstInteraction",
      1);

  // Second interaction on page 1 DOES NOT log.
  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id_1);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToFirstInteraction",
      1);

  // Interaction on page 2 LOGS again.
  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id_2);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToFirstInteraction",
      2);
}

// Tests that the time elapsed between receiving server predictions and the
// first interaction with an Autofill AI-relevant form is correctly recorded.
// It also verifies that this metric is logged at most once per page by
// checking that subsequent interactions on the same UKM source ID do not
// trigger additional logs, while a new page (source ID) does.
TEST_F(AutofillAiManagerTest,
       LoadedServerPredictionsToFirstInteractionTiming_NonAiForm) {
  base::HistogramTester histogram_tester;
  test::FormDescription form_description = {.fields = {{.role = COMPANY_NAME}}};
  FormData form = test::GetFormData(form_description);
  FormStructure form_structure = FormStructure(form);
  AddPredictionsToFormStructure(form_structure, {{COMPANY_NAME}});
  form_structure.set_server_predictions_received_timestamp(
      base::TimeTicks::Now() - base::Seconds(2));

  ukm::SourceId ukm_source_id_1 =
      ukm::ConvertToSourceId(1, ukm::SourceIdType::NAVIGATION_ID);

  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id_1);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.TimingInterval.LoadedServerPredictionsToFirstInteraction",
      0);
}

// Tests that the Autofill AI personal context cache readiness on first
// interaction is logged at most once per page (deduplicated by UKM source ID).
TEST_F(AutofillAiManagerTest,
       PersonalContextCacheReadinessOnFirstInteraction_Deduplication) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{"ambient_autofill_supported_entity_types", "Passport"}});
  autofill_client().GetPrefs()->SetBoolean(
      prefs::kAutofillAiIdentityEntitiesEnabled, true);

  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  FormStructure form_structure = FormStructure(form);
  AddPredictionsToFormStructure(form_structure, {{PASSPORT_NUMBER}});

  AddOrUpdateEntityInstance(GetPassportEntityInstance());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(pcontext_manager(), GetPrefetchStatusByEntityType(
                                      EntityType(EntityTypeName::kPassport)))
      .WillRepeatedly(Return(
          AutofillAiPersonalContextAccessManager::RequestStatus::kSuccess));

  ukm::SourceId ukm_source_id =
      ukm::ConvertToSourceId(1, ukm::SourceIdType::NAVIGATION_ID);

  // First interaction on page logs.
  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Cache.ReadinessOnFirstInteraction",
      PersonalContextCacheReadinessOnFirstInteraction::kResolvedWithData, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Cache.ReadinessOnFirstInteraction.Passport",
      PersonalContextCacheReadinessOnFirstInteraction::kResolvedWithData, 1);

  // Second interaction on same page DOES NOT log.
  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.PersonalContext.Cache.ReadinessOnFirstInteraction", 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.PersonalContext.Cache.ReadinessOnFirstInteraction.Passport",
      1);
}

// Tests that the update callback is run with new suggestions when prefetch
// completes successfully and the loading suggestion was shown.
TEST_F(AutofillAiManagerTest, OnPrefetchContextComplete_RunCallback) {
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  autofill_manager().AddSeenForm(form, {PASSPORT_NUMBER});
  const FormStructure* form_structure =
      autofill_manager().FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  const AutofillField* field = form_structure->field(0);
  ASSERT_TRUE(field);

  Suggestion fetching_suggestion(SuggestionType::kFetchingAmbientData);
  autofill_client().SetAutofillSuggestions({fetching_suggestion});

  base::MockCallback<AutofillAiManager::UpdateSuggestionsCallback> callback;
  manager().OnAutofillAiSuggestionsShown(*form_structure, *field,
                                         {fetching_suggestion}, /*metadata=*/{},
                                         /*ukm_source_id=*/{}, callback.Get());

  EXPECT_CALL(callback, Run);

  manager().OnPrefetchContextComplete(pcontext_manager(),
                                      base::span<const EntityInstance>());
}

// Tests that the update callback is not run if the loading suggestion was not
// shown.
TEST_F(AutofillAiManagerTest, OnPrefetchContextComplete_NoFetchingSuggestion) {
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  autofill_manager().AddSeenForm(form, {PASSPORT_NUMBER});
  const FormStructure* form_structure =
      autofill_manager().FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  const AutofillField* field = form_structure->field(0);
  ASSERT_TRUE(field);

  Suggestion other_suggestion(SuggestionType::kAddressEntry);
  autofill_client().SetAutofillSuggestions({other_suggestion});

  base::MockCallback<AutofillAiManager::UpdateSuggestionsCallback> callback;
  manager().OnAutofillAiSuggestionsShown(*form_structure, *field,
                                         {other_suggestion}, /*metadata=*/{},
                                         /*ukm_source_id=*/{}, callback.Get());

  EXPECT_CALL(callback, Run).Times(0);

  manager().OnPrefetchContextComplete(pcontext_manager(),
                                      base::span<const EntityInstance>());
}

// Tests that the update callback is not run if the form that triggered
// suggestions is no longer found.
TEST_F(AutofillAiManagerTest, OnPrefetchContextComplete_FormNotFound) {
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  autofill_manager().AddSeenForm(form, {PASSPORT_NUMBER});
  const FormStructure* form_structure =
      autofill_manager().FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  const AutofillField* field = form_structure->field(0);
  ASSERT_TRUE(field);

  Suggestion fetching_suggestion(SuggestionType::kFetchingAmbientData);
  autofill_client().SetAutofillSuggestions({fetching_suggestion});

  base::MockCallback<AutofillAiManager::UpdateSuggestionsCallback> callback;
  manager().OnAutofillAiSuggestionsShown(*form_structure, *field,
                                         {fetching_suggestion}, /*metadata=*/{},
                                         /*ukm_source_id=*/{}, callback.Get());

  DeleteAllAutofillDrivers();

  EXPECT_CALL(callback, Run).Times(0);

  manager().OnPrefetchContextComplete(pcontext_manager(),
                                      base::span<const EntityInstance>());
}

TEST_F(AutofillAiManagerTest,
       OnPrefetchContextComplete_Failure_NoFetchingSuggestion_DoNotShowToast) {
  EXPECT_CALL(autofill_client(), ShowAutofillAiPreFetchFailureNotification())
      .Times(0);
  manager().OnPrefetchContextComplete(pcontext_manager(), std::nullopt);
}

TEST_F(AutofillAiManagerTest,
       OnPrefetchContextComplete_Failure_WithLoadingSuggestion_RunsCallback) {
  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  autofill_manager().AddSeenForm(form, {PASSPORT_NUMBER});
  const FormStructure* form_structure =
      autofill_manager().FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  const AutofillField* field = form_structure->field(0);
  ASSERT_TRUE(field);

  Suggestion fetching_suggestion(SuggestionType::kFetchingAmbientData);
  autofill_client().SetAutofillSuggestions({fetching_suggestion});

  base::MockCallback<AutofillAiManager::UpdateSuggestionsCallback> callback;
  manager().OnAutofillAiSuggestionsShown(*form_structure, *field,
                                         {fetching_suggestion}, /*metadata=*/{},
                                         /*ukm_source_id=*/{}, callback.Get());

  EXPECT_CALL(callback, Run);
  EXPECT_CALL(autofill_client(), ShowAutofillAiPreFetchFailureNotification());

  manager().OnPrefetchContextComplete(pcontext_manager(), std::nullopt);
}

struct PersonalContextCacheReadinessTestCase {
  AutofillAiPersonalContextAccessManager::RequestStatus prefetch_status;
  bool has_entity_data;
  PersonalContextCacheReadinessOnFirstInteraction expected_readiness;
};

class AutofillAiManagerCacheReadinessTest
    : public AutofillAiManagerTest,
      public ::testing::WithParamInterface<
          PersonalContextCacheReadinessTestCase> {};

TEST_P(AutofillAiManagerCacheReadinessTest,
       PersonalContextCacheReadinessOnFirstInteraction) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAmbientAutofill,
      {{"ambient_autofill_supported_entity_types", "Passport"}});
  autofill_client().GetPrefs()->SetBoolean(
      prefs::kAutofillAiIdentityEntitiesEnabled, true);

  const PersonalContextCacheReadinessTestCase& test_case = GetParam();

  test::FormDescription form_description = {
      .fields = {{.role = PASSPORT_NUMBER}}};
  FormData form = test::GetFormData(form_description);
  FormStructure form_structure = FormStructure(form);
  AddPredictionsToFormStructure(form_structure, {{PASSPORT_NUMBER}});

  base::HistogramTester histogram_tester;

  EXPECT_CALL(pcontext_manager(), GetPrefetchStatusByEntityType(
                                      EntityType(EntityTypeName::kPassport)))
      .WillRepeatedly(Return(test_case.prefetch_status));

  if (test_case.has_entity_data) {
    AddOrUpdateEntityInstance(GetPassportEntityInstance());
  } else {
    std::vector<EntityInstance::EntityId> guids_to_remove;
    for (const auto& entity : GetEntityInstances()) {
      if (entity.type() == EntityType(EntityTypeName::kPassport)) {
        guids_to_remove.push_back(entity.guid());
      }
    }
    for (const auto& guid : guids_to_remove) {
      RemoveEntityInstance(guid);
    }
  }

  ukm::SourceId ukm_source_id =
      ukm::ConvertToSourceId(1, ukm::SourceIdType::NAVIGATION_ID);

  manager().OnFormInteracted(form_structure, *form_structure.field(0),
                             ukm_source_id);

  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Cache.ReadinessOnFirstInteraction",
      test_case.expected_readiness, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.PersonalContext.Cache.ReadinessOnFirstInteraction.Passport",
      test_case.expected_readiness, 1);
}

INSTANTIATE_TEST_SUITE_P(
    AutofillAiManagerTest,
    AutofillAiManagerCacheReadinessTest,
    ::testing::Values(
        PersonalContextCacheReadinessTestCase{
            AutofillAiPersonalContextAccessManager::RequestStatus::kNotStarted,
            false,
            PersonalContextCacheReadinessOnFirstInteraction::kNotStarted},
        PersonalContextCacheReadinessTestCase{
            AutofillAiPersonalContextAccessManager::RequestStatus::kPending,
            false,
            PersonalContextCacheReadinessOnFirstInteraction::kPendingInFlight},
        PersonalContextCacheReadinessTestCase{
            AutofillAiPersonalContextAccessManager::RequestStatus::kFailure,
            false, PersonalContextCacheReadinessOnFirstInteraction::kFailed},
        PersonalContextCacheReadinessTestCase{
            AutofillAiPersonalContextAccessManager::RequestStatus::kSuccess,
            false,
            PersonalContextCacheReadinessOnFirstInteraction::kResolvedEmpty},
        PersonalContextCacheReadinessTestCase{
            AutofillAiPersonalContextAccessManager::RequestStatus::kSuccess,
            true,
            PersonalContextCacheReadinessOnFirstInteraction::
                kResolvedWithData}));

}  // namespace
}  // namespace autofill
