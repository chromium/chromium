// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"

#include "base/containers/flat_set.h"
#include "base/i18n/language_tag.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_trigger_source.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager_test_api.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/metrics/payments/wallet_reminder_notice_metrics.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/network/autofill_ai/mock_autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/payments/test_payments_autofill_client.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/browser/proto/server.pb.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/signin/public/base/consent_level.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

// TODO(crbug.com/389629573): Refactor this test to handle only the
// implementation under `features::kAutofillAiWithDataSchema`
// flag.
namespace autofill {
namespace {

using enum SuggestionType;
using AutofillAiPayload = Suggestion::AutofillAiPayload;
using test::GetPassportEntityInstance;
using test::GetVehicleEntityInstance;
using test::MaskEntityInstance;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::NiceMock;
using ::testing::Optional;
using ::testing::Pointer;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::VariantWith;

auto HasType(SuggestionType expected_type) {
  return Field("Suggestion::type", &Suggestion::type, Eq(expected_type));
}

class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() = default;
  MockAutofillClient(const MockAutofillClient&) = delete;
  MockAutofillClient& operator=(const MockAutofillClient&) = delete;
  ~MockAutofillClient() override = default;

  MOCK_METHOD(void, ShowAutofillAiPreFetchFailureNotification, (), (override));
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
    manager_ = std::make_unique<AutofillAiManager>(&autofill_client());
  }
  void TearDown() override { DestroyAutofillClient(); }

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

  EntityDataManager& edm() { return *autofill_client().GetEntityDataManager(); }
  AutofillAiManager& manager() { return *manager_; }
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
  manager().OnFormSubmitted(*form, /*ukm_source_id=*/{});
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
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{});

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
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{});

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
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{});

  histogram_tester.ExpectTotalCount(
      "Autofill.Ai.KeyMetrics.FillingAcceptance.Order.PersonalContext", 0);
  EXPECT_EQ(manager().GetRecentUserInteractionForHats(form.global_id()),
            std::nullopt);
}

// Tests that `OnFormSubmitted()` records submission key and funnel metrics.
TEST_F(AutofillAiManagerTest, OnFormSubmitted_RecordsSubmissionMetrics) {
  FormData form =
      test::GetFormData({.fields = {{.role = NAME_FULL},
                                    {.role = PASSPORT_NUMBER},
                                    {.role = PHONE_HOME_WHOLE_NUMBER}}});
  FormStructure form_structure(form);
  AddPredictionsToFormStructure(
      form_structure,
      {{NAME_FULL}, {PASSPORT_NUMBER}, {PHONE_HOME_WHOLE_NUMBER}});
  manager().UpdateLoggerReadinessData(form_structure);

  base::HistogramTester histogram_tester;
  manager().OnFormSubmitted(form_structure, /*ukm_source_id=*/{});

  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingReadiness.Passport", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Funnel.Submitted.ReadinessAfterEligibility.Passport", false,
      1);
}

class AutofillAiManagerWalletReminderNoticeTest : public AutofillAiManagerTest {
 public:
  static constexpr char kDefaultUrl[] = "https://example.com";
  static constexpr char16_t kDefaultVehicleOwner[] = u"Jane Doe";
  static constexpr char16_t kDefaultPassportNumber[] = u"123";
  static constexpr char16_t kDefaultLicensePlate[] = u"XC-12-34";

  AutofillAiManagerWalletReminderNoticeTest() {
    notice_manager_ = SetupMockNoticeManager();
  }

  // The mock notice manager is owned by the `PaymentsAutofillClient`, which is
  // destroyed by the base class' `TearDown()`. Reset the pointer first to avoid
  // leaving a dangling `raw_ptr` behind.
  void TearDown() override {
    notice_manager_ = nullptr;
    AutofillAiManagerTest::TearDown();
  }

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
