// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/hash/hash.h"
#include "base/i18n/language_tag.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/metrics_hashes.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_format_string.h"
#include "components/autofill/core/browser/crowdsourcing/mock_autofill_crowdsourcing_manager.h"
#include "components/autofill/core/browser/crowdsourcing/test_votes_uploader.h"
#include "components/autofill/core/browser/crowdsourcing/votes_uploader_test_api.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager_test_api.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager_test_api.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager_test_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_i18n_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_test_api.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/payments/iban.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/data_quality/addresses/profile_token_quality.h"
#include "components/autofill/core/browser/data_quality/addresses/profile_token_quality_test_api.h"
#include "components/autofill/core/browser/data_quality/validation.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_import/autofill_ai/mock_autofill_ai_form_data_importer.h"
#include "components/autofill/core/browser/form_import/form_data_importer_test_api.h"
#include "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#include "components/autofill/core/browser/form_import/payments/payments_form_data_importer_test_api.h"
#include "components/autofill/core/browser/form_parsing/determine_regex_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager_observer.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/geo/alternative_state_name_map_test_util.h"
#include "components/autofill/core/browser/heuristic_source.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager_test_api.h"
#include "components/autofill/core/browser/integrators/autofill_ai/mock_autofill_ai_manager.h"
#include "components/autofill/core/browser/integrators/compose/autofill_compose_delegate.h"
#include "components/autofill/core/browser/integrators/compose/mock_autofill_compose_delegate.h"
#include "components/autofill/core/browser/integrators/identity_credential/identity_credential_delegate.h"
#include "components/autofill/core/browser/integrators/identity_credential/mock_identity_credential_delegate.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/mock_otp_manager.h"
#include "components/autofill/core/browser/integrators/optimization_guide/mock_autofill_optimization_guide_decider.h"
#include "components/autofill/core/browser/integrators/password_form_classification.h"
#include "components/autofill/core/browser/integrators/password_manager/mock_password_manager_delegate.h"
#include "components/autofill/core/browser/integrators/password_manager/password_manager_delegate.h"
#include "components/autofill/core/browser/integrators/touch_to_fill/touch_to_fill_autofill_delegate.h"
#include "components/autofill/core/browser/metrics/autofill_metrics_util.h"
#include "components/autofill/core/browser/metrics/form_events/form_events.h"
#include "components/autofill/core/browser/metrics/form_interactions_ukm_logger.h"
#include "components/autofill/core/browser/metrics/log_event.h"
#include "components/autofill/core/browser/metrics/loyalty_cards_metrics.h"
#include "components/autofill/core/browser/metrics/payments/iban_metrics.h"
#include "components/autofill/core/browser/metrics/ukm_metrics_test_util.h"
#include "components/autofill/core/browser/ml_model/autofill_ai/mock_autofill_ai_model_cache.h"
#include "components/autofill/core/browser/ml_model/autofill_ai/mock_autofill_ai_model_executor.h"
#include "components/autofill/core/browser/network/autofill_ai/mock_autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/payments/amount_extraction_manager.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/payments/credit_card_cvc_authenticator.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/test/mock_bnpl_manager.h"
#include "components/autofill/core/browser/payments/test/mock_multiple_request_payments_network_interface.h"
#include "components/autofill/core/browser/payments/test_credit_card_save_manager.h"
#include "components/autofill/core/browser/payments/test_payments_autofill_client.h"
#include "components/autofill/core/browser/payments/test_payments_network_interface.h"
#include "components/autofill/core/browser/proto/server.pb.h"
#include "components/autofill/core/browser/single_field_fillers/autocomplete/autocomplete_history_manager.h"
#include "components/autofill/core/browser/single_field_fillers/mock_single_field_fill_router.h"
#include "components/autofill/core/browser/single_field_fillers/single_field_fill_router.h"
#include "components/autofill/core/browser/strike_databases/payments/test_credit_card_save_strike_database.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/browser/suggestions/addresses/address_suggestion_generator.h"
#include "components/autofill/core/browser/suggestions/payments/payments_suggestion_generator_util.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_test_helpers.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "components/autofill/core/browser/test_utils/vote_uploads_test_matchers.h"
#include "components/autofill/core/browser/ui/payments/bubble_show_options.h"
#include "components/autofill/core/browser/ui/test_autofill_external_delegate.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_entry.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_table_label_sensitive.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/browser/webdata/mock_autofill_webdata_service.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_debug_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/credit_card_network_identifiers.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/signatures.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/personal_context/core/mock_personal_context_eligibility_service.h"
#include "components/prefs/pref_service.h"
#include "components/security_state/core/security_state.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync/test/test_sync_service.h"
#include "components/translate/core/common/language_detection_details.h"
#include "components/variations/variations_associated_data.h"
#include "net/base/url_util.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_canon.h"

namespace autofill {
namespace {

using ::autofill::autofill_metrics::GetUkmEvents;
using ::autofill::autofill_metrics::UkmEventsAre;
using ::autofill::mojom::SubmissionIndicatorEvent;
using ::autofill::mojom::SubmissionSource;
using ::autofill::test::AddFieldPredictionsToForm;
using ::autofill::test::CreateFieldPrediction;
using ::autofill::test::CreateTestAddressFormData;
using ::autofill::test::CreateTestFormField;
using ::autofill::test::CreateTestHybridSignUpFormData;
using ::autofill::test::CreateTestIbanFormData;
using ::autofill::test::MakeGuid;
using ::base::Bucket;
using ::base::BucketsAre;
using ::base::UTF8ToUTF16;
using ::base::test::RunCallback;
using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::AnyOf;
using ::testing::AtLeast;
using ::testing::Contains;
using ::testing::DoAll;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::Mock;
using ::testing::MockFunction;
using ::testing::NiceMock;
using ::testing::Not;
using ::testing::Optional;
using ::testing::Property;
using ::testing::Ref;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::UnorderedElementsAre;
using ::testing::ValuesIn;
using ::testing::VariantWith;
using ::testing::WithParamInterface;
using upload_contents_matchers::FieldAutofillTypeIs;
using upload_contents_matchers::FieldsAre;
using upload_contents_matchers::FormSignatureIs;
using upload_contents_matchers::ObservedSubmissionIs;
using upload_contents_matchers::StructuralFormSignatureIs;
using UkmAutofillKeyMetricsType = ukm::builders::Autofill_KeyMetrics;

constexpr Suggestion::Icon kAddressEntryIcon = Suggestion::Icon::kAccount;

// Action `SaveArgElementsTo<k>(pointer)` saves the value pointed to by the
// `k`th (0-based) argument of the mock function by moving it to `*pointer`.
ACTION_TEMPLATE(SaveArgElementsTo,
                HAS_1_TEMPLATE_PARAMS(int, k),
                AND_1_VALUE_PARAMS(pointer)) {
  auto span = testing::get<k>(args);
  pointer->assign(span.begin(), span.end());
}

MATCHER_P(SameGlobalId, form_data, negation ? "does not equal" : "equals") {
  return arg.global_id() == form_data.global_id();
}

gfx::Rect GetFakeCaretBounds(const FormFieldData& focused_field) {
  gfx::PointF p = focused_field.bounds().origin();
  return gfx::Rect(gfx::Point(p.x(), p.y()), gfx::Size(0, 10));
}
struct TestAddressFillData {
  TestAddressFillData(const char* first,
                      const char* middle,
                      const char* last,
                      const char* address1,
                      const char* address2,
                      const char* city,
                      const char* state,
                      const char* postal_code,
                      const char* country,
                      const char* country_short,
                      const char* phone,
                      const char* email,
                      const char* company)
      : first(first),
        middle(middle),
        last(last),
        address1(address1),
        address2(address2),
        city(city),
        state(state),
        postal_code(postal_code),
        country(country),
        country_short(country_short),
        phone(phone),
        email(email),
        company(company) {}

  const char* first;
  const char* middle;
  const char* last;
  const char* address1;
  const char* address2;
  const char* city;
  const char* state;
  const char* postal_code;
  const char* country;
  const char* country_short;
  const char* phone;
  const char* email;
  const char* company;
};

struct TestCardFillData {
  TestCardFillData(const char* name_on_card,
                   const char* card_number,
                   const char* expiration_month,
                   const char* expiration_year,
                   bool use_month_type)
      : name_on_card(name_on_card),
        card_number(card_number),
        expiration_month(expiration_month),
        expiration_year(expiration_year),
        use_month_type(use_month_type) {}
  const char* name_on_card;
  const char* card_number;
  const char* expiration_month;
  const char* expiration_year;
  bool use_month_type;
};

const TestAddressFillData
    kEmptyAddressFillData("", "", "", "", "", "", "", "", "", "", "", "", "");

const TestCardFillData kEmptyCardFillData("",
                                          "",
                                          "",
                                          "",
                                          /*use_month_type=*/false);

const TestCardFillData kElvisCardFillData("Elvis Presley",
                                          "4234567890123456",
                                          "04",
                                          "2999",
                                          /*use_month_type*/ false);

TestAddressFillData GetElvisAddressFillData() {
  return {"Elvis",
          "Aaron",
          "Presley",
          "3734 Elvis Presley Blvd.",
          "Apt. 10",
          "Memphis",
          "Tennessee",
          "38116",
          "United States",
          "US",
          "2345678901",
          "theking@gmail.com",
          "RCA"};
}

one_time_tokens::OneTimeToken CreateOneTimeToken() {
  return one_time_tokens::OneTimeToken(
      one_time_tokens::OneTimeTokenType::kSmsOtp, "123456",
      base::TimeTicks::Now());
}

// Matches a AskForValuesToFillFieldLogEvent by equality of fields.
auto Equal(const AskForValuesToFillFieldLogEvent& expected) {
  return VariantWith<AskForValuesToFillFieldLogEvent>(AllOf(
      Field("has_suggestion", &AskForValuesToFillFieldLogEvent::has_suggestion,
            expected.has_suggestion),
      Field("suggestion_is_shown",
            &AskForValuesToFillFieldLogEvent::suggestion_is_shown,
            expected.suggestion_is_shown)));
}

// Matches a TriggerFillFieldLogEvent by equality of fields.
auto Equal(const TriggerFillFieldLogEvent& expected) {
  return VariantWith<TriggerFillFieldLogEvent>(
      AllOf(Field("fill_event_id", &TriggerFillFieldLogEvent::fill_event_id,
                  expected.fill_event_id),
            Field("data_type", &TriggerFillFieldLogEvent::data_type,
                  expected.data_type),
            Field("associated_country_code",
                  &TriggerFillFieldLogEvent::associated_country_code,
                  expected.associated_country_code),
            Field("timestamp", &TriggerFillFieldLogEvent::timestamp,
                  expected.timestamp)));
}

// Matches a FillFieldLogEvent by equality of fields. Use FillEventId(-1) if
// you want to ignore the fill_event_id.
auto Equal(const FillFieldLogEvent& expected) {
  return VariantWith<FillFieldLogEvent>(AllOf(
      testing::Conditional(
          expected.fill_event_id == FillEventId(-1), _,
          Field("fill_event_id", &FillFieldLogEvent::fill_event_id,
                expected.fill_event_id)),
      Field("had_value_before_filling",
            &FillFieldLogEvent::had_value_before_filling,
            expected.had_value_before_filling),
      Field("autofill_skipped_status",
            &FillFieldLogEvent::autofill_skipped_status,
            expected.autofill_skipped_status),
      Field("was_autofilled_before_security_policy",
            &FillFieldLogEvent::was_autofilled_before_security_policy,
            expected.was_autofilled_before_security_policy),
      Field("had_value_after_filling",
            &FillFieldLogEvent::had_value_after_filling,
            expected.had_value_after_filling),
      Field("filling_prevented_by_iframe_security_policy",
            &FillFieldLogEvent::filling_prevented_by_iframe_security_policy,
            expected.filling_prevented_by_iframe_security_policy)));
}

// Matches a TypingFieldLogEvent by equality of fields.
auto Equal(const TypingFieldLogEvent& expected) {
  return VariantWith<TypingFieldLogEvent>(Field(
      "has_value_after_typing", &TypingFieldLogEvent::has_value_after_typing,
      expected.has_value_after_typing));
}

// Matches a HeuristicPredictionFieldLogEvent by equality of fields.
auto Equal(const HeuristicPredictionFieldLogEvent& expected) {
  return VariantWith<HeuristicPredictionFieldLogEvent>(AllOf(
      Field("field_type", &HeuristicPredictionFieldLogEvent::field_type,
            expected.field_type),
      Field("heuristic_source",
            &HeuristicPredictionFieldLogEvent::heuristic_source,
            expected.heuristic_source),
      Field("is_active_heuristic_source",
            &HeuristicPredictionFieldLogEvent::is_active_heuristic_source,
            expected.is_active_heuristic_source),
      Field("rank_in_field_signature_group",
            &HeuristicPredictionFieldLogEvent::rank_in_field_signature_group,
            expected.rank_in_field_signature_group)));
}

// Matches a AutocompleteAttributeFieldLogEvent by equality of fields.
auto Equal(const AutocompleteAttributeFieldLogEvent& expected) {
  return VariantWith<AutocompleteAttributeFieldLogEvent>(AllOf(
      Field("html_type", &AutocompleteAttributeFieldLogEvent::html_type,
            expected.html_type),
      Field("html_mode", &AutocompleteAttributeFieldLogEvent::html_mode,
            expected.html_mode),
      Field("rank_in_field_signature_group",
            &AutocompleteAttributeFieldLogEvent::rank_in_field_signature_group,
            expected.rank_in_field_signature_group)));
}

// Matches a ServerPredictionFieldLogEvent by equality of fields.
auto Equal(const ServerPredictionFieldLogEvent& expected) {
  return VariantWith<ServerPredictionFieldLogEvent>(AllOf(
      Field("server_type1", &ServerPredictionFieldLogEvent::server_type1,
            expected.server_type1),
      Field("prediction_source1",
            &ServerPredictionFieldLogEvent::prediction_source1,
            expected.prediction_source1),
      Field("server_type2", &ServerPredictionFieldLogEvent::server_type2,
            expected.server_type2),
      Field("prediction_source2",
            &ServerPredictionFieldLogEvent::prediction_source2,
            expected.prediction_source2),
      Field("server_type_prediction_is_override",
            &ServerPredictionFieldLogEvent::server_type_prediction_is_override,
            expected.server_type_prediction_is_override),
      Field("rank_in_field_signature_group",
            &ServerPredictionFieldLogEvent::rank_in_field_signature_group,
            expected.rank_in_field_signature_group)));
}

// Matches a RationalizationFieldLogEvent by equality of fields.
auto Equal(const RationalizationFieldLogEvent& expected) {
  return VariantWith<RationalizationFieldLogEvent>(
      AllOf(Field("field_type", &RationalizationFieldLogEvent::field_type,
                  expected.field_type),
            Field("section_id", &RationalizationFieldLogEvent::section_id,
                  expected.section_id),
            Field("type_changed", &RationalizationFieldLogEvent::type_changed,
                  expected.type_changed)));
}

// Matches a AblationFieldLogEvent by equality of fields.
auto Equal(const AblationFieldLogEvent& expected) {
  return VariantWith<AblationFieldLogEvent>(
      AllOf(Field("ablation_group", &AblationFieldLogEvent::ablation_group,
                  expected.ablation_group),
            Field("conditional_ablation_group",
                  &AblationFieldLogEvent::conditional_ablation_group,
                  expected.conditional_ablation_group),
            Field("day_in_ablation_window",
                  &AblationFieldLogEvent::day_in_ablation_window,
                  expected.day_in_ablation_window)));
}

// Matches a vector of FieldLogEventType objects by equality of fields of each
// log event type.
auto ArrayEquals(
    const std::vector<AutofillField::FieldLogEventType>& expected) {
  static_assert(
      std::variant_size<AutofillField::FieldLogEventType>() == 10,
      "If you add a new field event type, you need to update this function");
  std::vector<Matcher<AutofillField::FieldLogEventType>> matchers;
  for (const auto& event : expected) {
    if (std::holds_alternative<AskForValuesToFillFieldLogEvent>(event)) {
      matchers.push_back(
          Equal(std::get<AskForValuesToFillFieldLogEvent>(event)));
    } else if (std::holds_alternative<TriggerFillFieldLogEvent>(event)) {
      matchers.push_back(Equal(std::get<TriggerFillFieldLogEvent>(event)));
    } else if (std::holds_alternative<FillFieldLogEvent>(event)) {
      matchers.push_back(Equal(std::get<FillFieldLogEvent>(event)));
    } else if (std::holds_alternative<TypingFieldLogEvent>(event)) {
      matchers.push_back(Equal(std::get<TypingFieldLogEvent>(event)));
    } else if (std::holds_alternative<HeuristicPredictionFieldLogEvent>(
                   event)) {
      matchers.push_back(
          Equal(std::get<HeuristicPredictionFieldLogEvent>(event)));
    } else if (std::holds_alternative<AutocompleteAttributeFieldLogEvent>(
                   event)) {
      matchers.push_back(
          Equal(std::get<AutocompleteAttributeFieldLogEvent>(event)));
    } else if (std::holds_alternative<ServerPredictionFieldLogEvent>(event)) {
      matchers.push_back(Equal(std::get<ServerPredictionFieldLogEvent>(event)));
    } else if (std::holds_alternative<RationalizationFieldLogEvent>(event)) {
      matchers.push_back(Equal(std::get<RationalizationFieldLogEvent>(event)));
    } else if (std::holds_alternative<AblationFieldLogEvent>(event)) {
      matchers.push_back(Equal(std::get<AblationFieldLogEvent>(event)));
    } else {
      NOTREACHED();
    }
  }
  return ElementsAreArray(matchers);
}

// Matches a FillFieldLogEvent by equality of fields. Use FillEventId(-1) if
// you want to ignore the fill_event_id.
auto EqualsFillFieldLogEvent(const FillFieldLogEvent& expected) {
  return AllOf(
      testing::Conditional(
          expected.fill_event_id == FillEventId(-1), _,
          Field("fill_event_id", &FillFieldLogEvent::fill_event_id,
                expected.fill_event_id)),
      Field("had_value_before_filling",
            &FillFieldLogEvent::had_value_before_filling,
            expected.had_value_before_filling),
      Field("autofill_skipped_status",
            &FillFieldLogEvent::autofill_skipped_status,
            expected.autofill_skipped_status),
      Field("was_autofilled_before_security_policy",
            &FillFieldLogEvent::was_autofilled_before_security_policy,
            expected.was_autofilled_before_security_policy),
      Field("had_value_after_filling",
            &FillFieldLogEvent::had_value_after_filling,
            expected.had_value_after_filling),
      Field("filling_prevented_by_iframe_security_policy",
            &FillFieldLogEvent::filling_prevented_by_iframe_security_policy,
            expected.filling_prevented_by_iframe_security_policy));
}

const std::string kElvisProfileGuid = MakeGuid(1);

class MockCreditCardAccessManager : public CreditCardAccessManager {
 public:
  explicit MockCreditCardAccessManager(BrowserAutofillManager* bam)
      : CreditCardAccessManager(bam) {
    ON_CALL(*this, FetchCreditCard)
        .WillByDefault([this](const CreditCard* card,
                              bool require_user_confirmation,
                              OnCreditCardFetchedCallback cb) {
          CreditCardAccessManager::FetchCreditCard(
              card, require_user_confirmation, std::move(cb));
        });
  }

  MOCK_METHOD(void, PrepareToFetchCreditCard, (), (override));
  MOCK_METHOD(void,
              FetchCreditCard,
              (const CreditCard* card,
               bool require_user_confirmation,
               OnCreditCardFetchedCallback on_credit_card_fetched),
              (override));
};

class MockPaymentsAutofillClient : public payments::TestPaymentsAutofillClient {
 public:
  explicit MockPaymentsAutofillClient(AutofillClient* client)
      : payments::TestPaymentsAutofillClient(client) {
    ON_CALL(*this, GetIbanManager).WillByDefault([this] {
      return payments::TestPaymentsAutofillClient::GetIbanManager();
    });
  }
  ~MockPaymentsAutofillClient() override = default;

  MOCK_METHOD(bool, HasCreditCardScanFeature, (), (const, override));
  MOCK_METHOD(void,
              OnCardDataAvailable,
              (const FilledCardInformationBubbleOptions&, const url::Origin&),
              (override));
  MOCK_METHOD(MockIbanManager*, GetIbanManager, (), (override));
};

class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() {
    ON_CALL(*this, GetAutocompleteHistoryManager).WillByDefault([this] {
      return TestAutofillClient::GetAutocompleteHistoryManager();
    });
  }
  MockAutofillClient(const MockAutofillClient&) = delete;
  MockAutofillClient& operator=(const MockAutofillClient&) = delete;
  ~MockAutofillClient() override = default;

  void Init(syncer::TestSyncService* sync_service) {
    auto create_payments_autofill_client = [this] {
      auto x = std::make_unique<NiceMock<MockPaymentsAutofillClient>>(this);
      x->set_payments_network_interface(
          std::make_unique<payments::TestPaymentsNetworkInterface>(
              GetURLLoaderFactory(), GetIdentityManager(),
              &GetPersonalDataManager()));
      x->set_multiple_request_payments_network_interface(
          std::make_unique<
              payments::MockMultipleRequestPaymentsNetworkInterface>(
              GetURLLoaderFactory(), *GetIdentityManager()));
      return x;
    };

    auto create_credit_card_save_manager = [this] {
      auto x = std::make_unique<TestCreditCardSaveManager>(this);
      x->SetCreditCardUploadEnabled(true);
      return x;
    };

    set_payments_autofill_client(create_payments_autofill_client());
    GetPersonalDataManager().SetSyncServiceForTest(sync_service);
    set_test_strike_database(std::make_unique<TestStrikeDatabase>());
    set_single_field_fill_router(
        std::make_unique<NiceMock<MockSingleFieldFillRouter>>(
            GetAutocompleteHistoryManager(),
            GetPaymentsAutofillClient()->GetIbanManager(),
            GetPaymentsAutofillClient()->GetMerchantPromoCodeManager()));
    set_crowdsourcing_manager(
        std::make_unique<NiceMock<MockAutofillCrowdsourcingManager>>(this));
    set_password_manager_delegate(
        std::make_unique<NiceMock<MockPasswordManagerDelegate>>());
    test_api(GetPersonalDataManager().address_data_manager())
        .set_auto_accept_address_imports(true);
    test_api(GetFormDataImporter()->GetPaymentsFormDataImporter())
        .set_credit_card_save_manager(create_credit_card_save_manager());
    test_api(GetFormDataImporter()->GetPaymentsFormDataImporter())
        .set_iban_save_manager(std::make_unique<IbanSaveManager>(this));
  }

  MOCK_METHOD(void, GetAiPageContent, (GetAiPageContentCallback), (override));
  MOCK_METHOD(AutofillAiModelCache*, GetAutofillAiModelCache, (), (override));
  MOCK_METHOD(AutofillAiModelExecutor*,
              GetAutofillAiModelExecutor,
              (),
              (override));
  MOCK_METHOD(profile_metrics::BrowserProfileType,
              GetProfileType,
              (),
              (const, override));
  MOCK_METHOD(void,
              HideSuggestions,
              (SuggestionHidingReason reason,
               std::optional<FillingProduct> product),
              (override));
  MOCK_METHOD(void,
              TriggerPersonalizationAndTrustSurveys,
              (FillingProduct filling_product,
               const HatsSurveyStringData& field_filling_stats_data),
              (override));
  MOCK_METHOD(AutocompleteHistoryManager*,
              GetAutocompleteHistoryManager,
              (),
              (override));
  MOCK_METHOD(AutofillComposeDelegate*, GetComposeDelegate, (), (override));
  MOCK_METHOD(bool,
              ShowAutofillFieldIphForFeature,
              (const FormFieldData& field, AutofillClient::IphFeature feature),
              (override));
  MOCK_METHOD(void, HideAutofillFieldIph, (), (override));
  MOCK_METHOD(bool, IsGlicConsented, (), (const, override));
  MOCK_METHOD(bool, IsTabInActorMode, (), (const, override));
  MOCK_METHOD(AutofillAiManager*, GetAutofillAiManager, (), (override));
  MOCK_METHOD(void, ShowAutofillAiPrivateInferenceNotice, (), (override));
};

class MockTouchToFillPaymentMethodDelegate
    : public TouchToFillPaymentMethodDelegate {
 public:
  static std::unique_ptr<MockTouchToFillPaymentMethodDelegate> Create(
      BrowserAutofillManager* manager) {
    auto delegate =
        std::make_unique<NiceMock<MockTouchToFillPaymentMethodDelegate>>();
    ON_CALL(*delegate, GetAutofillManager()).WillByDefault(ReturnRef(*manager));
    ON_CALL(*delegate, IsShowingTouchToFill()).WillByDefault(Return(false));
    return delegate;
  }

  MockTouchToFillPaymentMethodDelegate() = default;
  MockTouchToFillPaymentMethodDelegate(
      const MockTouchToFillPaymentMethodDelegate&) = delete;
  MockTouchToFillPaymentMethodDelegate& operator=(
      const MockTouchToFillPaymentMethodDelegate&) = delete;
  ~MockTouchToFillPaymentMethodDelegate() override = default;

  MOCK_METHOD(BrowserAutofillManager&, GetAutofillManager, (), (override));
  MOCK_METHOD(bool,
              IntendsToShowTouchToFill,
              (FormGlobalId, FieldGlobalId),
              (override));
  MOCK_METHOD(bool,
              TryToShowTouchToFill,
              (const FormData&, const FormFieldData&),
              (override));
  MOCK_METHOD(bool,
              ShowTouchToFillForAllLoyaltyCards,
              (const FormData&, const FormFieldData&),
              (override));
  MOCK_METHOD(bool, IsShowingTouchToFill, (), (override));
  MOCK_METHOD(void, HideTouchToFill, (), (override));
  MOCK_METHOD(void, Reset, (), (override));
  MOCK_METHOD(bool, ShouldShowScanCreditCard, (), (override));
  MOCK_METHOD(bool, ShouldShowGPayLogo, (), (const, override));
  MOCK_METHOD(void, ScanCreditCard, (), (override));
  MOCK_METHOD(void, OnCreditCardScanned, (const CreditCard& card), (override));
  MOCK_METHOD(void, ShowPaymentMethodSettings, (), (override));
  MOCK_METHOD(void,
              CreditCardSuggestionSelected,
              (std::string unique_id, bool is_virtual),
              (override));
  MOCK_METHOD(void,
              BnplSuggestionSelected,
              (std::optional<int64_t> extracted_amount),
              (override));
  MOCK_METHOD(void, OnUserDecisionToUseSavedCards, (), (override));
  MOCK_METHOD(void,
              IbanSuggestionSelected,
              ((std::variant<Iban::Guid, Iban::InstrumentId>)),
              (override));
  MOCK_METHOD(void,
              LoyaltyCardSuggestionSelected,
              (const LoyaltyCard& loyalty_card),
              (override));
  MOCK_METHOD(void,
              OnDismissed,
              (bool dismissed_by_user, bool should_reshow),
              (override));
  MOCK_METHOD(void,
              OnBnplIssuerSuggestionSelected,
              (const std::string& issuer_id),
              (override));
  MOCK_METHOD(void, OnBnplTosAccepted, (), (override));
  MOCK_METHOD(void,
              LogMetricsAfterSubmission,
              (const FormStructure&),
              (override));
  MOCK_METHOD(void,
              SetCancelCallback,
              (base::OnceClosure cancel_callback),
              (override));
  MOCK_METHOD(void,
              SetSelectedIssuerCallback,
              (base::OnceCallback<void(BnplIssuer)> selected_issuer_callback),
              (override));
  MOCK_METHOD(void,
              SetBnplTosAcceptCallback,
              (base::OnceClosure cancel_callback),
              (override));
};

class MockTouchToFillAutofillDelegate : public TouchToFillAutofillDelegate {
 public:
  static std::unique_ptr<MockTouchToFillAutofillDelegate> Create(
      BrowserAutofillManager* manager) {
    auto delegate =
        std::make_unique<testing::NiceMock<MockTouchToFillAutofillDelegate>>();
    ON_CALL(*delegate, IsShowingTouchToFill())
        .WillByDefault(testing::Return(false));
    return delegate;
  }

  MockTouchToFillAutofillDelegate() = default;
  MockTouchToFillAutofillDelegate(const MockTouchToFillAutofillDelegate&) =
      delete;
  MockTouchToFillAutofillDelegate& operator=(
      const MockTouchToFillAutofillDelegate&) = delete;
  ~MockTouchToFillAutofillDelegate() override = default;

  MOCK_METHOD(bool,
              IntendsToShowTouchToFill,
              (FormGlobalId, FieldGlobalId),
              (override));
  MOCK_METHOD(bool,
              TryToShowTouchToFill,
              (const FormData&, const FormFieldData&),
              (override));
  MOCK_METHOD(bool, IsShowingTouchToFill, (), (override));
  MOCK_METHOD(void, HideTouchToFill, (), (override));
  MOCK_METHOD(void, OnNoticeAcknowledged, (), (override));
  MOCK_METHOD(void, OnSettingsLinkClicked, (), (override));
  MOCK_METHOD(void, OnDismissed, (), (override));
};

class MockAutofillDriver : public TestAutofillDriver {
 public:
  using TestAutofillDriver::TestAutofillDriver;
  MockAutofillDriver(const MockAutofillDriver&) = delete;
  MockAutofillDriver& operator=(const MockAutofillDriver&) = delete;

  // Mock methods to enable testability.
  MOCK_METHOD((base::flat_set<FieldGlobalId>),
              ApplyFormAction,
              (mojom::FormActionType action_type,
               mojom::ActionPersistence action_persistence,
               base::span<const FormFieldData> data,
               const FillId& fill_id,
               bool supports_refill,
               const url::Origin& triggered_origin,
               (const absl::flat_hash_map<FieldGlobalId, FieldType>&)),
              (override));
  MOCK_METHOD(void,
              ApplyFieldAction,
              (mojom::FieldActionType action_type,
               mojom::ActionPersistence action_persistence,
               const FieldGlobalId& field_id,
               const std::u16string& value,
               IsSensitiveValue is_sensitive),
              (override));
  MOCK_METHOD(void,
              SendTypePredictionsToRenderer,
              ((const FormStructure&)),
              (override));
  MOCK_METHOD(bool, CanShowAutofillUi, (), (const, override));
};

class MockAmountExtractionManager : public payments::AmountExtractionManager {
 public:
  explicit MockAmountExtractionManager(TestBrowserAutofillManager* test_manager)
      : AmountExtractionManager(test_manager) {
    ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
                test_manager->client().GetAutofillOptimizationGuideDecider()),
            IsUrlEligibleForBnplIssuer)
        .WillByDefault(Return(true));
  }

  MOCK_METHOD(DenseSet<EligibleFeature>,
              GetEligibleFeatures,
              (bool is_autofill_payments_enabled,
               const std::vector<Suggestion>& suggestions,
               FieldType field_type),
              (const, override));
  MOCK_METHOD(void,
              TriggerCheckoutAmountExtraction,
              (AmountExtractionCallback),
              (override));
};

class TestBrowserAutofillManager : public autofill::TestBrowserAutofillManager {
 public:
  explicit TestBrowserAutofillManager(AutofillDriver* driver)
      : autofill::TestBrowserAutofillManager(driver) {
    set_touch_to_fill_payment_method_delegate(
        MockTouchToFillPaymentMethodDelegate::Create(this));
    set_touch_to_fill_autofill_delegate(
        MockTouchToFillAutofillDelegate::Create(this));
    test_api(*this).SetExternalDelegate(
        std::make_unique<TestAutofillExternalDelegate>(this));
    test_api(*this).set_credit_card_access_manager(
        std::make_unique<NiceMock<MockCreditCardAccessManager>>(this));
    test_api(*this).set_bnpl_manager(
        std::make_unique<NiceMock<MockBnplManager>>(this));
    test_api(*this).set_amount_extraction_manager(
        std::make_unique<NiceMock<MockAmountExtractionManager>>(this));
  }

  autofill_metrics::FormEventLoggerBase* GetFormEventLoggerForTesting(
      const AutofillField& field) {
    return GetEventFormLogger(field);
  }

  using autofill::TestBrowserAutofillManager::TestBrowserAutofillManager;

  using AutofillManager::GetCurrentPageLanguage;
};

AutofillProfile FillDataToAutofillProfile(const TestAddressFillData& data) {
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  test::SetProfileInfo(&profile, test::SetProfileInfoOptionsBuilder()
                                     .with_first_name(data.first)
                                     .with_middle_name(data.middle)
                                     .with_last_name(data.last)
                                     .with_email(data.email)
                                     .with_company(data.company)
                                     .with_address1(data.address1)
                                     .with_address2(data.address2)
                                     .with_city(data.city)
                                     .with_state(data.state)
                                     .with_zipcode(data.postal_code)
                                     .with_country(data.country_short)
                                     .with_phone(data.phone)
                                     .Build());
  return profile;
}

void ExpectFilledField(std::string_view expected_label,
                       std::string_view expected_name,
                       std::string_view expected_value,
                       FormControlType expected_form_control_type,
                       const FormFieldData& field) {
  SCOPED_TRACE(expected_label);
  EXPECT_EQ(UTF8ToUTF16(expected_label), field.label());
  EXPECT_EQ(UTF8ToUTF16(expected_name), field.name());
  EXPECT_EQ(UTF8ToUTF16(expected_value), field.value());
  EXPECT_EQ(expected_form_control_type, field.form_control_type());
}

// Verifies that the |filled_form| has been filled with the given data.
// Verifies address fields if |has_address_fields| is true, and verifies
// credit card fields if |has_credit_card_fields| is true. Verifies both if both
// are true. |use_month_type| is used for credit card input month type.
void ExpectFilledForm(
    const FormData& filled_form,
    const std::optional<TestAddressFillData>& address_fill_data,
    const std::optional<TestCardFillData>& card_fill_data) {
  // The number of fields in the address and credit card forms created above.
  constexpr size_t kAddressFormSize = 11;
  constexpr size_t kCreditCardFormSizeMonthType = 4;
  constexpr size_t kCreditCardFormSizeNotMonthType = 5;

  EXPECT_EQ(u"MyForm", filled_form.name());
  EXPECT_EQ(GURL("https://myform.com/form.html"), filled_form.url());
  EXPECT_EQ(GURL("https://myform.com/submit.html"), filled_form.action());

  size_t form_size = 0;
  if (address_fill_data) {
    form_size += kAddressFormSize;
  }
  if (card_fill_data) {
    form_size += card_fill_data->use_month_type
                     ? kCreditCardFormSizeMonthType
                     : kCreditCardFormSizeNotMonthType;
  }
  ASSERT_EQ(form_size, filled_form.fields().size());

  if (address_fill_data) {
    ExpectFilledField("First Name", "firstname", address_fill_data->first,
                      FormControlType::kInputText, filled_form.fields()[0]);
    ExpectFilledField("Middle Name", "middlename", address_fill_data->middle,
                      FormControlType::kInputText, filled_form.fields()[1]);
    ExpectFilledField("Last Name", "lastname", address_fill_data->last,
                      FormControlType::kInputText, filled_form.fields()[2]);
    ExpectFilledField("Address Line 1", "addr1", address_fill_data->address1,
                      FormControlType::kInputText, filled_form.fields()[3]);
    ExpectFilledField("Address Line 2", "addr2", address_fill_data->address2,
                      FormControlType::kInputText, filled_form.fields()[4]);
    ExpectFilledField("City", "city", address_fill_data->city,
                      FormControlType::kInputText, filled_form.fields()[5]);
    ExpectFilledField("State", "state", address_fill_data->state,
                      FormControlType::kInputText, filled_form.fields()[6]);
    ExpectFilledField("Postal Code", "zipcode", address_fill_data->postal_code,
                      FormControlType::kInputText, filled_form.fields()[7]);
    ExpectFilledField("Country", "country", address_fill_data->country,
                      FormControlType::kInputText, filled_form.fields()[8]);
    ExpectFilledField("Phone Number", "phonenumber", address_fill_data->phone,
                      FormControlType::kInputTelephone,
                      filled_form.fields()[9]);
    ExpectFilledField("Email", "email", address_fill_data->email,
                      FormControlType::kInputEmail, filled_form.fields()[10]);
  }

  if (card_fill_data) {
    size_t offset = address_fill_data ? kAddressFormSize : 0;
    ExpectFilledField("Name on Card", "nameoncard",
                      card_fill_data->name_on_card, FormControlType::kInputText,
                      filled_form.fields()[offset + 0]);
    ExpectFilledField("Card Number", "cardnumber", card_fill_data->card_number,
                      FormControlType::kInputText,
                      filled_form.fields()[offset + 1]);
    if (card_fill_data->use_month_type) {
      std::string exp_year = card_fill_data->expiration_year;
      std::string exp_month = card_fill_data->expiration_month;
      std::string date;
      if (!exp_year.empty() && !exp_month.empty()) {
        date = exp_year + "-" + exp_month;
      }

      ExpectFilledField("Expiration Date", "ccmonth", date,
                        FormControlType::kInputMonth,
                        filled_form.fields()[offset + 2]);
    } else {
      ExpectFilledField(
          "Expiration Date", "ccmonth", card_fill_data->expiration_month,
          FormControlType::kInputText, filled_form.fields()[offset + 2]);
      ExpectFilledField("", "ccyear", card_fill_data->expiration_year,
                        FormControlType::kInputText,
                        filled_form.fields()[offset + 3]);
    }
  }
}

void ExpectFilledAddressFormElvis(const FormData& filled_form,
                                  bool has_credit_card_fields) {
  std::optional<TestCardFillData> expected_card_fill_data;
  if (has_credit_card_fields) {
    expected_card_fill_data = kEmptyCardFillData;
  }
  ExpectFilledForm(filled_form, GetElvisAddressFillData(),
                   expected_card_fill_data);
}

void ExpectFilledCreditCardFormElvis(const FormData& filled_form,
                                     bool has_address_fields) {
  std::optional<TestAddressFillData> expected_address_fill_data;
  if (has_address_fields) {
    expected_address_fill_data = kEmptyAddressFillData;
  }
  ExpectFilledForm(filled_form, expected_address_fill_data, kElvisCardFillData);
}

// Returns a matcher that checks a `FormData`'s renderer id.
auto FormHasRendererId(FormRendererId form_renderer_id) {
  return Property(&FormData::global_id,
                  Field(&FormGlobalId::renderer_id, form_renderer_id));
}

class BrowserAutofillManagerTest : public testing::Test,
                                   public WithTestAutofillClientDriverManager<
                                       NiceMock<MockAutofillClient>,
                                       NiceMock<MockAutofillDriver>,
                                       TestBrowserAutofillManager,
                                       NiceMock<MockPaymentsAutofillClient>> {
 public:
  explicit BrowserAutofillManagerTest(
      const std::vector<base::test::FeatureRef>& enabled_features = {})
      : scoped_feature_list_(enabled_features, /*disabled_features=*/{}) {}

  void SetUp() override {
    // Advance the mock clock to a fixed, arbitrary, somewhat recent date.
    base::Time year2020;
    ASSERT_TRUE(base::Time::FromString("01/01/20", &year2020));
    FastForwardBy(year2020 - base::Time::Now());

    InitAutofillClient();
    autofill_client().Init(&sync_service());
    CreateAndActivateAutofillDriver();

    // Initialize the TestPersonalDataManager with some default data.
    CreateTestAutofillProfiles();
    CreateTestCreditCards();

    // Mandatory re-auth is required for credit card autofill on automotive, so
    // the authenticator response needs to be properly mocked.
#if BUILDFLAG(IS_ANDROID)
    payments_autofill_client()
        .SetUpDeviceBiometricAuthenticatorSuccessOnAutomotive();
#endif
    ON_CALL(autofill_driver(), CanShowAutofillUi).WillByDefault(Return(true));
  }

  void TearDown() override {
    DestroyAutofillClient();
    mock_autocomplete_history_manager_.reset();
    mock_web_data_service_.reset();
  }

  void FastForwardBy(base::TimeDelta time_delta) {
    task_environment_.FastForwardBy(time_delta);
  }

  void MockAutocompleteSuggestions(const std::u16string& field_name,
                                   const std::vector<std::u16string>& values) {
    if (!mock_web_data_service_) {
      mock_web_data_service_ =
          base::MakeRefCounted<NiceMock<MockAutofillWebDataService>>();
      mock_autocomplete_history_manager_ =
          std::make_unique<NiceMock<MockAutocompleteHistoryManager>>(
              mock_web_data_service_);
      ON_CALL(*mock_autocomplete_history_manager_, OnGetSingleFieldSuggestions)
          .WillByDefault(
              [this](const FormData& form, const FormStructure* form_structure,
                     const FormFieldData& field,
                     const AutofillField* autofill_field,
                     AutofillClient& client,
                     SingleFieldFillRouter::OnSuggestionsReturnedCallback
                         on_suggestions_returned) {
                mock_autocomplete_history_manager_
                    ->AutocompleteHistoryManager::OnGetSingleFieldSuggestions(
                        form, form_structure, field, autofill_field, client,
                        std::move(on_suggestions_returned));
              });
      ON_CALL(autofill_client(), GetAutocompleteHistoryManager)
          .WillByDefault(Return(mock_autocomplete_history_manager_.get()));
    }
    ON_CALL(*mock_web_data_service_,
            GetFormValuesForElementName(field_name, _, _, _))
        .WillByDefault(
            [this, field_name, values](
                const std::u16string&, const std::u16string&, int,
                base::OnceCallback<void(WebDataServiceBase::Handle,
                                        std::unique_ptr<WDTypedResult>)>
                    callback) {
              constexpr WebDataServiceBase::Handle kDbQueryId = 100;
              std::vector<AutocompleteEntry> entries;
              for (const std::u16string& value : values) {
                entries.emplace_back(AutocompleteKey(field_name, value),
                                     base::Time::Now(), base::Time::Now());
              }
              auto result =
                  std::make_unique<WDResult<std::vector<AutocompleteEntry>>>(
                      AUTOFILL_VALUE_RESULT, std::move(entries));
              task_environment_.GetMainThreadTaskRunner()->PostTask(
                  FROM_HERE, base::BindOnce(std::move(callback), kDbQueryId,
                                            std::move(result)));
              return kDbQueryId;
            });
  }

  std::pair<FormStructure*, AutofillField*> GetCachedFormAndField(
      const FormGlobalId& form_id,
      const FieldGlobalId& field_id) {
    FormStructure* cached_form =
        test_api(autofill_manager()).FindCachedFormById(form_id);
    if (!cached_form) {
      return {};
    }
    return {cached_form, cached_form->GetFieldById(field_id)};
  }

  void OnAskForValuesToFill(
      const FormData& form,
      const FormFieldData& field,
      AutofillSuggestionTriggerSource trigger_source =
          AutofillSuggestionTriggerSource::kTextFieldValueChanged,
      std::optional<PasswordSuggestionRequest> password_request =
          std::nullopt) {
    autofill_manager().OnAskForValuesToFill(
        form, field.global_id(), GetFakeCaretBounds(field), trigger_source,
        std::move(password_request), AutofillManagerTestApi::pass_key());
  }

  void DidShowSuggestions(const FormData& form,
                          size_t field_index = 0,
                          SuggestionType type = SuggestionType::kAddressEntry) {
    autofill_manager().DidShowSuggestions(
        {Suggestion(type)}, /*metadata=*/{}, form.global_id(),
        form.fields()[field_index].global_id(), {});
  }

  void TryToShowTouchToFill(const FormData& form,
                            const FormFieldData& field,
                            bool form_element_was_clicked) {
    autofill_manager().OnAskForValuesToFill(
        form, field.global_id(), GetFakeCaretBounds(field),
        form_element_was_clicked
            ? AutofillSuggestionTriggerSource::kFormControlElementClicked
            : AutofillSuggestionTriggerSource::kTextFieldValueChanged,
        std::nullopt, AutofillManagerTestApi::pass_key());
  }

  void FormsSeen(const std::vector<FormData>& forms) {
    autofill_manager().OnFormsSeen(/*updated_forms=*/forms,
                                   /*removed_forms=*/{},
                                   AutofillManagerTestApi::pass_key());
  }

  void FormSubmitted(const FormData& form) {
    autofill_manager().OnFormSubmitted(form, SubmissionSource::FORM_SUBMISSION,
                                       AutofillManagerTestApi::pass_key());
  }

  // TODO(crbug.com/40227071): Have separate functions for profile and credit
  // card filling.
  void AutofillForm(
      const FormData& form,
      const FormFieldData& field,
      std::string guid,
      AutofillTriggerSource trigger_source = AutofillTriggerSource::kPopup) {
    autofill_manager().OnAskForValuesToFill(
        form, field.global_id(), GetFakeCaretBounds(field),
        AutofillSuggestionTriggerSource::kTextFieldDidReceiveKeyDown,
        std::nullopt, AutofillManagerTestApi::pass_key());
    if (const AutofillProfile* profile =
            personal_data().address_data_manager().GetProfileByGUID(guid)) {
      autofill_manager().FillOrPreviewForm(
          mojom::ActionPersistence::kFill, form.global_id(), field.global_id(),
          FillingProduct::kAddress, profile, trigger_source,
          /*require_user_confirmation=*/false, /*blocked_fields=*/{});
    } else if (const CreditCard* card =
                   personal_data().payments_data_manager().GetCreditCardByGUID(
                       guid)) {
      autofill_manager().FillOrPreviewForm(
          mojom::ActionPersistence::kFill, form.global_id(), field.global_id(),
          FillingProduct::kCreditCard, card, trigger_source,
          /*require_user_confirmation=*/false, /*blocked_fields=*/{});
    }
    test_api(autofill_manager()).RunPendingPostFillTasks();
  }

  // Fakes an autofill of `input_form` and returns the `FormData` with the
  // filled values.
  FormData AutofillFormAndGetResults(
      const FormData& input_form,
      const FormFieldData& input_field,
      std::string guid,
      AutofillTriggerSource trigger_source = AutofillTriggerSource::kPopup) {
    std::vector<FormFieldData> filled_fields;
    EXPECT_CALL(autofill_driver(), ApplyFormAction)
        .WillOnce([&filled_fields](
                      mojom::FormActionType action_type,
                      mojom::ActionPersistence action_persistence,
                      base::span<const FormFieldData> data,
                      const FillId& fill_id, bool supports_refill,
                      const url::Origin& triggered_origin,
                      const absl::flat_hash_map<FieldGlobalId, FieldType>&) {
          filled_fields = std::vector<FormFieldData>(data.begin(), data.end());
          return base::MakeFlatSet<FieldGlobalId>(data, {},
                                                  &FormFieldData::global_id);
        });
    AutofillForm(input_form, input_field, guid, trigger_source);
    FormData result_form = input_form;
    // Copy the filled data into the form.
    for (FormFieldData& field : test_api(result_form).fields()) {
      if (auto it = std::ranges::find(filled_fields, field.global_id(),
                                      &FormFieldData::global_id);
          it != filled_fields.end()) {
        field = *it;
      }
    }
    return result_form;
  }

  FormData CreateTestCreditCardFormData(bool is_https, bool use_month_type) {
    FormData form;
    AppendTestCreditCardFormData(&form, is_https, use_month_type);
    return form;
  }

  // Populates |form| with data corresponding to a simple credit card form.
  // Note that this actually appends fields to the form data, which can be
  // useful for building up more complex test forms.
  void AppendTestCreditCardFormData(FormData* form,
                                    bool is_https,
                                    bool use_month_type) {
    form->set_name(u"MyForm");
    if (is_https) {
      form->set_url(GURL("https://myform.com/form.html"));
      form->set_action(GURL("https://myform.com/submit.html"));
    } else {
      form->set_url(GURL("http://myform.com/form.html"));
      form->set_action(GURL("http://myform.com/submit.html"));
    }
    autofill_client().set_last_committed_primary_main_frame_url(form->url());

    auto append_field = [&](FormFieldData field) {
      field.set_origin(url::Origin::Create(form->url()));
      test_api(*form).Append(std::move(field));
    };

    append_field(CreateTestFormField("Name on Card", "nameoncard", "",
                                     FormControlType::kInputText));
    append_field(CreateTestFormField("Card Number", "cardnumber", "",
                                     FormControlType::kInputText));
    if (use_month_type) {
      append_field(CreateTestFormField("Expiration Date", "ccmonth", "",
                                       FormControlType::kInputMonth));
    } else {
      append_field(CreateTestFormField("Expiration Date", "ccmonth", "",
                                       FormControlType::kInputText));
      append_field(
          CreateTestFormField("", "ccyear", "", FormControlType::kInputText));
    }
    append_field(
        CreateTestFormField("CVC", "cvc", "", FormControlType::kInputText));
  }

  void PrepareForRealPanResponse(FormData* form) {
    // This line silences the warning from PaymentsNetworkInterface about
    // matching sync and Payments server types.
    base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
        "sync-url", "https://google.com");

    AppendTestCreditCardFormData(form, /*is_https=*/true,
                                 /*use_month_type=*/false);
    FormsSeen({*form});
    CreditCard card =
        CreditCard(CreditCard::RecordType::kMaskedServerCard, "a123");
    test::SetCreditCardInfo(&card, "John Dillinger", "1881" /* Visa */, "01",
                            "2017", "1");
    card.SetNetworkForMaskedCard(kVisaCard);

    EXPECT_CALL(autofill_driver(), ApplyFormAction).Times(AtLeast(1));
    autofill_manager().FillOrPreviewForm(
        mojom::ActionPersistence::kFill, form->global_id(),
        form->fields()[0].global_id(), FillingProduct::kCreditCard, &card,
        AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
        /*blocked_fields=*/{});
    test_api(autofill_manager()).RunPendingPostFillTasks();
  }

  void OnDidGetRealPan(
      payments::PaymentsAutofillClient::PaymentsRpcResult result,
      const std::string& real_pan,
      bool is_virtual_card = false) {
    payments::FullCardRequest& full_card_request =
        payments_autofill_client()
            .GetCvcAuthenticator()
            .full_card_request_for_testing();

    // Mock user response.
    payments::FullCardRequest::UserProvidedUnmaskDetails details;
    details.cvc = u"123";
    static_cast<CardUnmaskDelegate&>(full_card_request)
        .OnUnmaskPromptAccepted(details);

    // Mock payments response.
    payments::UnmaskResponseDetails response;
    response.card_type = is_virtual_card ? payments::PaymentsAutofillClient::
                                               PaymentsRpcCardType::kVirtualCard
                                         : payments::PaymentsAutofillClient::
                                               PaymentsRpcCardType::kServerCard;
    full_card_request.OnDidGetRealPan(result, response.with_real_pan(real_pan));
    test_api(autofill_manager()).RunPendingPostFillTasks();
  }

  // Convenience method to cast the FullCardRequest into a CardUnmaskDelegate.
  CardUnmaskDelegate& full_card_unmask_delegate() {
    payments::FullCardRequest& full_card_request =
        payments_autofill_client()
            .GetCvcAuthenticator()
            .full_card_request_for_testing();
    return static_cast<CardUnmaskDelegate&>(full_card_request);
  }

  void DisableAutofillViaAblation(
      base::test::ScopedFeatureList& scoped_feature_list,
      bool for_addresses,
      bool for_credit_cards) {
    base::FieldTrialParams feature_parameters{
        {features::kAutofillAblationStudyEnabledForAddressesParam.name,
         base::ToString(for_addresses)},
        {features::kAutofillAblationStudyEnabledForPaymentsParam.name,
         base::ToString(for_credit_cards)},
        {features::kAutofillAblationStudyAblationWeightPerMilleParam.name,
         "1000"},
    };
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        features::kAutofillEnableAblationStudy, feature_parameters);
  }

  syncer::TestSyncService& sync_service() { return sync_service_; }

  MockSingleFieldFillRouter& single_field_fill_router() {
    return static_cast<MockSingleFieldFillRouter&>(
        autofill_client().GetSingleFieldFillRouter());
  }

  TestPersonalDataManager& personal_data() {
    return autofill_client().GetPersonalDataManager();
  }

  MockAutofillCrowdsourcingManager& crowdsourcing_manager() {
    return static_cast<MockAutofillCrowdsourcingManager&>(
        autofill_client().GetCrowdsourcingManager());
  }

  MockTouchToFillPaymentMethodDelegate& touch_to_fill_delegate() {
    return *static_cast<MockTouchToFillPaymentMethodDelegate*>(
        autofill_manager().touch_to_fill_payment_method_delegate());
  }

  MockTouchToFillAutofillDelegate& touch_to_fill_autofill_delegate() {
    return *static_cast<MockTouchToFillAutofillDelegate*>(
        autofill_manager().touch_to_fill_autofill_delegate());
  }

  MockCreditCardAccessManager& cc_access_manager() {
    return static_cast<MockCreditCardAccessManager&>(
        *autofill_manager().GetCreditCardAccessManager());
  }

  MockAmountExtractionManager& amount_extraction_manager() {
    return static_cast<MockAmountExtractionManager&>(
        autofill_manager().GetAmountExtractionManager());
  }

  TestAutofillExternalDelegate* external_delegate() {
    return static_cast<TestAutofillExternalDelegate*>(
        test_api(autofill_manager()).external_delegate());
  }

  MockIbanManager& iban_manager() {
    return *static_cast<MockIbanManager*>(
        payments_autofill_client().GetIbanManager());
  }

  MockMerchantPromoCodeManager& merchant_promo_code_manager() {
    return *static_cast<MockMerchantPromoCodeManager*>(
        payments_autofill_client().GetMerchantPromoCodeManager());
  }

  MockAutocompleteHistoryManager& autocomplete_history_manager() {
    return *static_cast<MockAutocompleteHistoryManager*>(
        autofill_client().GetAutocompleteHistoryManager());
  }

  MockPasswordManagerDelegate& password_delegate() {
    return *static_cast<MockPasswordManagerDelegate*>(
        autofill_client().GetPasswordManagerDelegate(FieldGlobalId()));
  }

 private:
  void CreateTestAutofillProfiles() {
    AutofillProfile profile1 =
        FillDataToAutofillProfile(GetElvisAddressFillData());
    profile1.set_guid(kElvisProfileGuid);
    profile1.usage_history().set_use_date(base::Time::Now() - base::Days(2));
    personal_data().address_data_manager().AddProfile(profile1);

    AutofillProfile profile2(
        i18n_model_definition::kLegacyHierarchyCountryCode);
    test::SetProfileInfo(&profile2, test::SetProfileInfoOptionsBuilder()
                                        .with_first_name("Charles")
                                        .with_middle_name("Hardin")
                                        .with_last_name("Holley")
                                        .with_email("buddy@gmail.com")
                                        .with_company("Decca")
                                        .with_address1("123 Apple St.")
                                        .with_address2("unit 6")
                                        .with_city("Lubbock")
                                        .with_state("Texas")
                                        .with_zipcode("79401")
                                        .with_country("US")
                                        .with_phone("23456789012")
                                        .Build());
    profile2.set_guid(MakeGuid(2));
    profile2.usage_history().set_use_date(base::Time::Now() - base::Days(1));
    personal_data().address_data_manager().AddProfile(profile2);

    AutofillProfile profile3(
        i18n_model_definition::kLegacyHierarchyCountryCode);
    test::SetProfileInfo(
        &profile3,
        test::SetProfileInfoOptionsBuilder().with_country("US").Build());
    profile3.set_guid(MakeGuid(3));
    profile3.usage_history().set_use_date(base::Time::Now());
    personal_data().address_data_manager().AddProfile(profile3);
  }

  void CreateTestCreditCards() {
    CreditCard credit_card1;
    test::SetCreditCardInfo(&credit_card1, "Elvis Presley",
                            "4234567890123456",  // Visa
                            "04", "2999", "1");
    credit_card1.set_guid(MakeGuid(4));
    credit_card1.usage_history().set_use_count(10);
    credit_card1.usage_history().set_use_date(base::Time::Now() -
                                              base::Days(5));
    personal_data().payments_data_manager().AddCreditCard(credit_card1);

    CreditCard credit_card2;
    test::SetCreditCardInfo(&credit_card2, "Buddy Holly",
                            "5187654321098765",  // Mastercard
                            "10", "2998", "1");
    credit_card2.set_guid(MakeGuid(5));
    credit_card2.usage_history().set_use_count(5);
    credit_card2.usage_history().set_use_date(base::Time::Now() -
                                              base::Days(4));
    personal_data().payments_data_manager().AddCreditCard(credit_card2);

    CreditCard credit_card3;
    test::SetCreditCardInfo(&credit_card3, "", "", "08", "2999", "");
    credit_card3.set_guid(MakeGuid(6));
    personal_data().payments_data_manager().AddCreditCard(credit_card3);
  }

  // The feature list must be destroyed after `task_environment_` to avoid race
  // conditions in base/threading/platform_thread_android.cc:
  // crbug.com/582602077
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  syncer::TestSyncService sync_service_;
  scoped_refptr<NiceMock<MockAutofillWebDataService>> mock_web_data_service_;
  std::unique_ptr<NiceMock<MockAutocompleteHistoryManager>>
      mock_autocomplete_history_manager_;
};

// Test that the correct logger is returned for an address field.
TEST_F(BrowserAutofillManagerTest, GetEventFormLogger_Address) {
  AutofillField field;
  field.SetTypeTo(AutofillType(ADDRESS_HOME_STREET_ADDRESS), std::nullopt);
  ASSERT_NE(autofill_manager().GetFormEventLoggerForTesting(field), nullptr);
  EXPECT_EQ(autofill_manager()
                .GetFormEventLoggerForTesting(field)
                ->GetFormTypeNameForTesting(),
            "Address");
}

// Test that the correct logger is returned for a credit card field.
TEST_F(BrowserAutofillManagerTest, GetEventFormLogger_CreditCard) {
  AutofillField field;
  field.SetTypeTo(AutofillType(CREDIT_CARD_NUMBER), std::nullopt);
  ASSERT_NE(autofill_manager().GetFormEventLoggerForTesting(field), nullptr);
  EXPECT_EQ(autofill_manager()
                .GetFormEventLoggerForTesting(field)
                ->GetFormTypeNameForTesting(),
            "CreditCard");
}

// Test that the correct logger is returned for a credit card field.
TEST_F(BrowserAutofillManagerTest, GetEventFormLogger_CVC) {
  AutofillField field;
  field.SetTypeTo(AutofillType(CREDIT_CARD_STANDALONE_VERIFICATION_CODE),
                  std::nullopt);
  ASSERT_NE(autofill_manager().GetFormEventLoggerForTesting(field), nullptr);
  EXPECT_EQ(autofill_manager()
                .GetFormEventLoggerForTesting(field)
                ->GetFormTypeNameForTesting(),
            "CreditCard");
}

// Test that the correct logger is returned for a one time password field.
TEST_F(BrowserAutofillManagerTest, GetEventFormLogger_Otp) {
  AutofillField otp_field;
  otp_field.SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);
  EXPECT_EQ(autofill_manager()
                .GetFormEventLoggerForTesting(otp_field)
                ->GetFormTypeNameForTesting(),
            "OneTimePassword");
}

// Test that the correct logger is returned for a password field..
TEST_F(BrowserAutofillManagerTest, GetEventFormLogger_Password) {
  AutofillField otp_field;
  otp_field.SetTypeTo(AutofillType(PASSWORD), std::nullopt);
  // The password manager is not using the logging facilities autofill provides.
  EXPECT_EQ(autofill_manager().GetFormEventLoggerForTesting(otp_field),
            nullptr);
}

// Test that calling OnFormsSeen consecutively with a different set of forms
// will query for each separately.
TEST_F(BrowserAutofillManagerTest, OnFormsSeen_DifferentFormStructures) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormData form2 = test::GetFormData({.fields = {{.role = NAME_FIRST},
                                                 {.role = NAME_LAST},
                                                 {.role = EMAIL_ADDRESS}}});

  EXPECT_CALL(crowdsourcing_manager(), StartQueryRequest).Times(AnyNumber());
  EXPECT_CALL(crowdsourcing_manager(),
              StartQueryRequest(
                  ElementsAre(FormHasRendererId(form.renderer_id())), _, _));
  EXPECT_CALL(crowdsourcing_manager(),
              StartQueryRequest(
                  ElementsAre(FormHasRendererId(form2.renderer_id())), _, _));
  FormsSeen({form});
  FormsSeen({form2});
}

// Test that when forms are seen, the renderer is updated with the predicted
// field types
TEST_F(BrowserAutofillManagerTest, OnFormsSeen_SendTypePredictionsToRenderer) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::debug::kAutofillShowTypePredictions);
  // Set up a queryable form.
  FormData form1 = CreateTestAddressFormData();

  // Set up a non-queryable form.
  FormData form2 =
      test::GetFormData({.fields = {{.label = u"Querty", .name = u"qwerty"}}});

  // Package the forms for observation.

  // Setup expectations.
  EXPECT_CALL(autofill_driver(), SendTypePredictionsToRenderer).Times(2);
  FormsSeen({form1, form2});
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Tests that the `kWebauthnSignInWithAnotherDevice` suggestion is present if
// the `PasswordManagerDelegate` returns it.
TEST_F(BrowserAutofillManagerTest, WebauthnSignInWithAnotherDeviceSuggestion) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));

  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_THAT(
      external_delegate()->suggestions(),
      Contains(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));
  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"buddy@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(u"theking@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice),
       CreateManageAddressesSuggestion()});
}

class BrowserAutofillManagerTrustedVaultTest
    : public BrowserAutofillManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserAutofillManagerTrustedVaultTest() {
    feature_list_.InitWithFeatureState(
        features::kAutofillNewSuggestionGeneration, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserAutofillManagerTrustedVaultTest,
                         testing::Bool());

// Tests that the `kPendingStateTrustedVaultError` suggestion is present if
// the `PasswordManagerDelegate` returns it, both when
// `kAutofillNewSuggestionGeneration` is enabled and disabled.
TEST_P(BrowserAutofillManagerTrustedVaultTest,
       TrustedVaultUnlockSuggestionMergedWithAddressSuggestions) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});

  EXPECT_CALL(password_delegate(),
              GetTrustedVaultUnlockSuggestion(form.fields()[0].global_id()))
      .WillOnce(
          Return(Suggestion(SuggestionType::kPendingStateTrustedVaultError)));

  OnAskForValuesToFill(form, form.fields()[0]);

  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"buddy@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(u"theking@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kPendingStateTrustedVaultError),
       CreateManageAddressesSuggestion()});
}

TEST_P(BrowserAutofillManagerTrustedVaultTest,
       TrustedVaultUnlockSuggestionInAutocompleteAddsStaticSeparator) {
  personal_data().test_address_data_manager().ClearProfiles();
  FormData form =
      test::GetFormData({.fields = {{.role = EMAIL_ADDRESS,
                                     .name = u"username",
                                     .autocomplete_attribute = "username"}}});
  FormsSeen({form});

  EXPECT_CALL(password_delegate(),
              GetTrustedVaultUnlockSuggestion(form.fields()[0].global_id()))
      .WillOnce(
          Return(Suggestion(SuggestionType::kPendingStateTrustedVaultError)));
  MockAutocompleteSuggestions(form.fields()[0].name(), {u"one", u"two"});

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"one", SuggestionType::kAutocompleteEntry),
       Suggestion(u"two", SuggestionType::kAutocompleteEntry),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kPendingStateTrustedVaultError)});
  ASSERT_EQ(external_delegate()->suggestions().size(), 4u);
  EXPECT_EQ(external_delegate()->suggestions()[2].filtration_policy,
            Suggestion::FiltrationPolicy::kStatic);
}

TEST_P(BrowserAutofillManagerTrustedVaultTest,
       TrustedVaultUnlockSuggestionStandaloneHasNoLeadingSeparator) {
  personal_data().test_address_data_manager().ClearProfiles();
  FormData form = test::GetFormData(
      {.fields = {{.role = EMAIL_ADDRESS,
                   .autocomplete_attribute = "username"}}});
  FormsSeen({form});

  ON_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillByDefault([](const FormData&, const FormStructure*,
                        const FormFieldData& field, const AutofillField*,
                        const AutofillClient&,
                        SingleFieldFillRouter::OnSuggestionsReturnedCallback
                            on_suggestions_returned) {
        std::move(on_suggestions_returned).Run(field.global_id(), {});
      });
  EXPECT_CALL(password_delegate(),
              GetTrustedVaultUnlockSuggestion(form.fields()[0].global_id()))
      .WillOnce(
          Return(Suggestion(SuggestionType::kPendingStateTrustedVaultError)));

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(SuggestionType::kPendingStateTrustedVaultError)});
}

TEST_P(BrowserAutofillManagerTrustedVaultTest,
       TrustedVaultUnlockAndWebauthnSuggestionsOrderedAboveManageAddress) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));
  EXPECT_CALL(password_delegate(),
              GetTrustedVaultUnlockSuggestion(form.fields()[0].global_id()))
      .WillOnce(
          Return(Suggestion(SuggestionType::kPendingStateTrustedVaultError)));

  OnAskForValuesToFill(form, form.fields()[0]);

  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"buddy@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(u"theking@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice),
       Suggestion(SuggestionType::kPendingStateTrustedVaultError),
       CreateManageAddressesSuggestion()});
}

TEST_P(BrowserAutofillManagerTrustedVaultTest,
       TrustedVaultUnlockSuggestion_SelectAndAccept) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});
  Suggestion suggestion(SuggestionType::kPendingStateTrustedVaultError);

  EXPECT_CALL(password_delegate(),
              GetTrustedVaultUnlockSuggestion(form.fields()[0].global_id()))
      .WillOnce(Return(suggestion));
  EXPECT_CALL(password_delegate(), SelectSuggestion(suggestion));
  EXPECT_CALL(password_delegate(), AcceptSuggestion(suggestion, _));

  OnAskForValuesToFill(form, form.fields()[0]);

  external_delegate()->DidSelectSuggestion(suggestion);
  external_delegate()->DidAcceptSuggestion(suggestion, {.multi_index = {0}});
}

// Tests that passkey and Trusted Vault footer merges are skipped when
// `trigger_source` does not include `FillingProduct::kPasskey` or
// `FillingProduct::kPassword`, both when `kAutofillNewSuggestionGeneration` is
// enabled and disabled.
TEST_P(BrowserAutofillManagerTrustedVaultTest,
       PasskeyAndTrustedVaultSkippedForUnrelatedTriggerSource) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});

  EXPECT_CALL(password_delegate(), GetWebauthnInlineQrCodeSuggestion).Times(0);
  EXPECT_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .Times(0);
  EXPECT_CALL(password_delegate(), GetTrustedVaultUnlockSuggestion).Times(0);

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kTextareaFocusedWithoutClick);
}

TEST_P(BrowserAutofillManagerTrustedVaultTest,
       DidShowSuggestions_AddressOnTypingWithTrustedVaultErrorDoesNotCrash) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAddressSuggestionsOnTyping};
  FormData form = test::GetFormData(
      {.fields = {{.role = UNKNOWN_TYPE, .value = u"bud"},
                  {.form_control_type = FormControlType::kInputPassword}}});
  ON_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillByDefault(
          [](const FormData&, const FormStructure*, const FormFieldData& field,
             const AutofillField*, const AutofillClient&,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback callback) {
            std::move(callback).Run(field.global_id(), {});
          });
  EXPECT_CALL(password_delegate(),
              GetTrustedVaultUnlockSuggestion(form.fields()[0].global_id()))
      .WillOnce(
          Return(Suggestion(SuggestionType::kPendingStateTrustedVaultError)));

  FormsSeen({form});
  OnAskForValuesToFill(form, form.fields()[0]);

  const std::vector<Suggestion>& suggestions =
      external_delegate()->suggestions();
  ASSERT_THAT(
      suggestions,
      AllOf(Contains(EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                                      u"buddy@gmail.com")),
            Contains(EqualsSuggestion(
                SuggestionType::kPendingStateTrustedVaultError))));

  autofill_client().SetAutofillSuggestions(suggestions);
  autofill_manager().DidShowSuggestions(suggestions, /*metadata=*/{},
                                        form.global_id(),
                                        form.fields()[0].global_id(), {});
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnInlineQrAndSignInWithAnotherDeviceSuggestion) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnInlineQrCodeSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnPasskeyQrCode)));
  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));

  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_THAT(external_delegate()->suggestions(),
              Contains(Suggestion(SuggestionType::kWebauthnPasskeyQrCode)));
  EXPECT_THAT(
      external_delegate()->suggestions(),
      Contains(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));
  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"buddy@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(u"theking@gmail.com", u"", Suggestion::Icon::kEmail,
                  SuggestionType::kAddressEntry),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kWebauthnPasskeyQrCode),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice),
       CreateManageAddressesSuggestion()});
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnSignInWithAnotherDeviceSuggestionInAutocomplete) {
  FormData form =
      test::GetFormData({.fields = {{.role = USERNAME,
                                     .name = u"username",
                                     .autocomplete_attribute = "webauthn"}}});
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));
  MockAutocompleteSuggestions(form.fields()[0].name(), {u"one", u"two"});

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kFormControlElementClicked);
  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"one", SuggestionType::kAutocompleteEntry),
       Suggestion(u"two", SuggestionType::kAutocompleteEntry),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)});
  ASSERT_EQ(external_delegate()->suggestions().size(), 4u);
  EXPECT_EQ(external_delegate()->suggestions()[2].filtration_policy,
            Suggestion::FiltrationPolicy::kStatic);
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnSignInWithAnotherDeviceSuggestionOrderedAboveUndo) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});
  form = AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);

  ON_CALL(password_delegate(), GetWebauthnInlineQrCodeSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnPasskeyQrCode)));
  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_THAT(
      external_delegate()->suggestions(),
      ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressFieldByFieldFilling,
                           u"buddy@gmail.com"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kWebauthnPasskeyQrCode),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kWebauthnSignInWithAnotherDevice),
          EqualsSuggestion(SuggestionType::kUndo),
          EqualsSuggestion(SuggestionType::kManageAddress)));
}

TEST_F(
    BrowserAutofillManagerTest,
    WebauthnInlineQrAndSignInWithAnotherDeviceSuggestion_NoOtherSuggestions) {
  FormData form = test::GetFormData(
      {.fields = {{.role = USERNAME, .autocomplete_attribute = "webauthn"}}});
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnInlineQrCodeSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnPasskeyQrCode)));
  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(SuggestionType::kWebauthnPasskeyQrCode),
       Suggestion(SuggestionType::kSeparator),
       Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)});
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnSignInWithAnotherDeviceSuggestion_NonWebauthnField) {
  FormData form =
      test::GetFormData({.fields = {{.role = EMAIL_ADDRESS,
                                     .autocomplete_attribute = "username"}}});
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(
          Return(Suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice)));

  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_THAT(external_delegate()->suggestions(),
              Not(Contains(Suggestion(
                  SuggestionType::kWebauthnSignInWithAnotherDevice))));
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnSignInWithAnotherDeviceSuggestion_NullOpt) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(Return(std::nullopt));  // Explicitly return nullopt

  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_THAT(external_delegate()->suggestions(),
              Not(Contains(Suggestion(
                  SuggestionType::kWebauthnSignInWithAnotherDevice))));
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnSignInWithAnotherDeviceSuggestion_Select) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});
  Suggestion suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice);

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(Return(suggestion));
  EXPECT_CALL(password_delegate(), SelectSuggestion(suggestion));

  OnAskForValuesToFill(form, form.fields()[0]);

  external_delegate()->DidSelectSuggestion(suggestion);
}

TEST_F(BrowserAutofillManagerTest,
       WebauthnSignInWithAnotherDeviceSuggestion_Accept) {
  FormData form = CreateTestHybridSignUpFormData();
  FormsSeen({form});
  Suggestion suggestion(SuggestionType::kWebauthnSignInWithAnotherDevice);

  ON_CALL(password_delegate(), GetWebauthnSignInWithAnotherDeviceSuggestion)
      .WillByDefault(Return(suggestion));
  EXPECT_CALL(password_delegate(), AcceptSuggestion(suggestion, _));

  OnAskForValuesToFill(form, form.fields()[0]);

  external_delegate()->DidAcceptSuggestion(suggestion, {.multi_index = {0}});
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Test that we return no suggestions when autofill is disabled.
TEST_F(BrowserAutofillManagerTest,
       GetProfileSuggestions_AutofillDisabledByUser) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Disable Autofill.
  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);

  OnAskForValuesToFill(form, form.fields()[0]);
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Tests that `GetProfileSuggestions()` does not return AddressOnTyping
// suggestions.
TEST_F(BrowserAutofillManagerTest,
       GetProfileSuggestions_DoesNotReturnAddressOnTypingSuggestions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAddressSuggestionsOnTyping},
      /*disabled_features=*/{features::kAutofillNewSuggestionGeneration});

  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  profile.SetInfo(ADDRESS_HOME_LINE1, u"sherman wallaby 42 sidney",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().test_address_data_manager().AddProfile(profile);

  FormData form =
      test::GetFormData({.fields = {{.role = UNKNOWN_TYPE, .value = u"she"}}});
  FormsSeen({form});

  EXPECT_THAT(test_api(autofill_manager())
                  .GetProfileSuggestions(form, form.fields()[0]),
              IsEmpty());
}

// Tests that when `features::kAutofillTrackSelectFieldEdits` is enabled,
// changing the selection of a <select> control is correctly recorded as a
// user modification in the UKM metrics.
TEST_F(BrowserAutofillManagerTest, OnSelectControlSelectionChanged) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillTrackSelectFieldEdits);

  FormData form = CreateTestAddressFormData();
  // Setup so the form is cached.
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);
  autofill_manager().OnSelectControlSelectionChanged(
      form, form.fields()[0].global_id(), AutofillManagerTestApi::pass_key());

  FormSubmitted(form);
  autofill_client().GetAutofillDriverFactory().Reset(autofill_driver());

  auto entries = GetUkmEvents(*autofill_client().GetUkmRecorder(),
                              UkmAutofillKeyMetricsType::kEntryName);
  ASSERT_EQ(1u, entries.size());
  EXPECT_THAT(
      entries[0],
      Contains(autofill_metrics::UkmMetricNameAndValue(
          UkmAutofillKeyMetricsType::kFormElementUserModificationsName, 1)));
}

// Tests that when `features::kAutofillTrackSelectFieldEdits` is disabled,
// changing the selection of a <select> control is ignored and NOT recorded
// as a user modification in the UKM metrics.
TEST_F(BrowserAutofillManagerTest, OnSelectControlSelectionChangedDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillTrackSelectFieldEdits);

  FormData form = CreateTestAddressFormData();
  // Setup so the form is cached.
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);
  autofill_manager().OnSelectControlSelectionChanged(
      form, form.fields()[0].global_id(), AutofillManagerTestApi::pass_key());

  FormSubmitted(form);
  autofill_client().GetAutofillDriverFactory().Reset(autofill_driver());

  auto entries = GetUkmEvents(*autofill_client().GetUkmRecorder(),
                              UkmAutofillKeyMetricsType::kEntryName);
  ASSERT_EQ(1u, entries.size());
  EXPECT_THAT(
      entries[0],
      Contains(autofill_metrics::UkmMetricNameAndValue(
          UkmAutofillKeyMetricsType::kFormElementUserModificationsName, 0)));
}

TEST_F(BrowserAutofillManagerTest, TestParseFormUntilInteractionMetric) {
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Advance time to check interaction metric.
  base::TimeDelta time_delta = base::Seconds(42);
  FastForwardBy(time_delta);

  base::HistogramTester histogram_tester;
  OnAskForValuesToFill(form, form.fields()[0]);

  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.Timing.ParseFormUntilInteraction2", time_delta,
      /*expected_bucket_count=*/1);
}

// Tests that single-field Autocomplete suggestions are returned to the
// `AutofillExternalDelegate`.
TEST_F(BrowserAutofillManagerTest,
       OnSuggestionsReturned_CallsExternalDelegate) {
  FormData form = test::GetFormData({NAME_FIRST});
  FormsSeen({form});

  MockAutocompleteSuggestions(form.fields()[0].name(), {u"one", u"two"});
  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);

  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kFormControlElementClicked);
  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"one", SuggestionType::kAutocompleteEntry),
       Suggestion(u"two", SuggestionType::kAutocompleteEntry)});
}

// Test that we return profile and credit card suggestions for combined forms.
TEST_F(BrowserAutofillManagerTest, GetAddressAndCreditCardSuggestions) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  const size_t first_credit_card_field = form.fields().size();
  AppendTestCreditCardFormData(&form, /*is_https=*/true,
                               /*use_month_type=*/false);
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);
  // Test that we sent the right values to the external delegate.
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntry),
                          EqualsSuggestion(SuggestionType::kAddressEntry),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kManageAddress)));

  FormFieldData& cc_number_field =
      test_api(form).field(first_credit_card_field + 1);
  ASSERT_EQ(cc_number_field.name(), u"cardnumber");
  OnAskForValuesToFill(form, cc_number_field);

  // Test that we sent the credit card suggestions to the external delegate.
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(SuggestionType::kCreditCardEntry),
                          EqualsSuggestion(SuggestionType::kCreditCardEntry),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kManageCreditCard)));
}

// Test that for non-https forms with both address and credit card fields, we
// only return address suggestions. Instead of credit card suggestions, we
// should return a warning explaining that credit card profile suggestions are
// unavailable when the form is not https.
TEST_F(BrowserAutofillManagerTest, GetAddressAndCreditCardSuggestionsNonHttps) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  const size_t first_credit_card_field = form.fields().size();
  AppendTestCreditCardFormData(&form, /*is_https=*/false,
                               /*use_month_type=*/false);
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);

  // Verify that suggestions are returned.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  FormFieldData& cc_number_field =
      test_api(form).field(first_credit_card_field + 1);
  ASSERT_EQ(cc_number_field.name(), u"cardnumber");
  OnAskForValuesToFill(form, cc_number_field);

  // Test that we sent the right values to the external delegate.
  external_delegate()->CheckSuggestions(
      cc_number_field.global_id(),
      {Suggestion(
          l10n_util::GetStringUTF16(IDS_AUTOFILL_WARNING_INSECURE_CONNECTION),
          u"", Suggestion::Icon::kNoIcon,
          SuggestionType::kInsecureContextPaymentDisabledMessage)});

  // Ensure that the single field suggestions are not considered for any
  // field.
  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  // Clear the test credit cards and try again -- we shouldn't return a warning.
  personal_data().test_payments_data_manager().ClearCreditCards();
  // Set the value of the trigger field to be longer than 3 characters, so that
  // the "Save and Fill" promo is not shown.
  cc_number_field.set_value(u"1234");
  OnAskForValuesToFill(form, cc_number_field);

  external_delegate()->CheckNoSuggestions(cc_number_field.global_id());
}

TEST_F(BrowserAutofillManagerTest,
       ShouldShowAddressSuggestionsIfCreditCardAutofillDisabled) {
  base::test::ScopedFeatureList features;
  DisableAutofillViaAblation(features, /*for_addresses=*/false,
                             /*for_credit_cards=*/true);

  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);
  // Verify that suggestions are returned.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

TEST_F(BrowserAutofillManagerTest,
       ShouldShowCreditCardSuggestionsIfAddressAutofillDisabled) {
  base::test::ScopedFeatureList features;
  DisableAutofillViaAblation(features, /*for_addresses=*/true,
                             /*for_credit_cards=*/false);

  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);
  // Verify that suggestions are returned.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

TEST_F(BrowserAutofillManagerTest,
       ShouldNotShowCreditCardsSuggestionsIfCreditCardAutofillDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  DisableAutofillViaAblation(scoped_feature_list, /*for_addresses=*/false,
                             /*for_credit_cards=*/true);

  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);

  // Check that credit card suggestions will not be available.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Test that credit card suggestions are shown for expiry type field when
// credit card number field is empty.
TEST_F(BrowserAutofillManagerTest,
       ShowCreditCardSuggestions_ForExpirationTypeField_IfEmptyCCNumber) {
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Expect that suggestions are returned for the expiry type field.
  const FormFieldData& expiry_type_field = form.fields()[2];
  OnAskForValuesToFill(form, expiry_type_field);
  EXPECT_FALSE(external_delegate()->suggestions().empty());
}

// Test that credit card suggestions are shown for expiry type field when
// credit card number field is not empty and has been autofilled.
TEST_F(
    BrowserAutofillManagerTest,
    ShowCreditCardSuggestions_ForExpirationTypeField_IfNonEmptyAutofilledCCNumber) {
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Fill data in CC Number field and set it as autofilled.
  test_api(form).field(1).set_value(u"4444 4444 4444 4444");
  test_api(form).field(1).set_is_autofilled_according_to_renderer(true);
  test_api(autofill_manager())
      .FindCachedFormById(form.global_id())
      ->field(1)
      ->AddFieldModifier(FieldModifier::kAutofill);

  // Expect that suggestions are returned for the expiry type field.
  const FormFieldData& expiry_type_field = form.fields()[2];
  OnAskForValuesToFill(form, expiry_type_field);
  EXPECT_FALSE(external_delegate()->suggestions().empty());
}

// Test that credit card suggestions are not shown for expiry type field when
// credit card number field is not empty and has not been autofilled.
TEST_F(
    BrowserAutofillManagerTest,
    DoNotShowCreditCardSuggestions_ForExpirationTypeField_IfNonEmptyNonAutofilledCCNumber) {
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Fill data in CC Number field and set it as not autofilled.
  test_api(form).field(1).set_value(u"4444 4444 4444 4444");
  test_api(form).field(1).set_is_autofilled_according_to_renderer(false);

  // Ensure that the single field suggestions are not considered for any
  // field.
  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  // Expect no suggestions are returned for the expiry type field.
  const FormFieldData& expiry_type_field = form.fields()[2];
  OnAskForValuesToFill(form, expiry_type_field);
  external_delegate()->CheckNoSuggestions(expiry_type_field.global_id());
}

TEST_F(BrowserAutofillManagerTest,
       ShouldNotShowAddressSuggestionsIfAddressAutofillDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  DisableAutofillViaAblation(scoped_feature_list, /*for_addresses=*/true,
                             /*for_credit_cards=*/false);

  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);

  // Check that credit card suggestions will not be available.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Tests that if the ablation study runs in dry-run mode, suggestions are
// shown even though the ablation study is enabled.
// This is basically a copy of
// ShouldNotShowAddressSuggestionsIfAddressAutofillDisabled, except that the
// dryrun flag ist set.
TEST_F(BrowserAutofillManagerTest,
       ShouldShowAddressSuggestionsIfAblationIsInDryRunMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  base::FieldTrialParams feature_parameters{
      {features::kAutofillAblationStudyEnabledForAddressesParam.name, "true"},
      {features::kAutofillAblationStudyEnabledForPaymentsParam.name, "true"},
      {features::kAutofillAblationStudyAblationWeightPerMilleParam.name,
       "1000"},
      {features::kAutofillAblationStudyIsDryRun.name, "true"}};
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillEnableAblationStudy, feature_parameters);

  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);

  // Verify that suggestions are returned.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  EXPECT_THAT(external_delegate()->suggestions(), Not(IsEmpty()));
}

// Tests that `AmountExtractionManager` should trigger amount extraction if
// credit card form is clicked and `BnplManager` is notified about suggestion
// generation.
TEST_F(BrowserAutofillManagerTest,
       ShouldTriggerAmountExtraction_IfCreditCardFormIsClicked) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillEnableAmountExtraction,
                            features::kAutofillEnableBuyNowPayLaterSyncing,
                            features::kAutofillEnableBuyNowPayLater},
      /*disabled_features=*/{features::kAutofillEnableAiBasedAmountExtraction});

  personal_data().test_payments_data_manager().AddBnplIssuer(
      test::GetTestUnlinkedBnplIssuer());
  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Test case for credit-card-number field.
  const FormFieldData& card_number_field = form.fields()[1];
  ASSERT_EQ(card_number_field.name(), u"cardnumber");

  DenseSet<MockAmountExtractionManager::EligibleFeature> features = {
      MockAmountExtractionManager::EligibleFeature::kBnpl};
  ON_CALL(amount_extraction_manager(), GetEligibleFeatures)
      .WillByDefault(Return(features));

  // Verify that the amount extraction is triggered.
  EXPECT_CALL(amount_extraction_manager(), TriggerCheckoutAmountExtraction);
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              NotifyOfSuggestionGeneration);

  OnAskForValuesToFill(form, card_number_field);

  // Verify that suggestions are returned as normal.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that `AmountExtractionManager` should not trigger amount extraction if
// a non-credit-card form is clicked and `BnplManager` is not notified about
// suggestion generation.
TEST_F(BrowserAutofillManagerTest,
       ShouldNotTriggerAmountExtraction_IfNonCreditCardFormIsClicked) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillEnableAmountExtraction,
                            features::kAutofillEnableBuyNowPayLaterSyncing,
                            features::kAutofillEnableBuyNowPayLater},
      /*disabled_features=*/{});

  personal_data().test_payments_data_manager().AddBnplIssuer(
      test::GetTestUnlinkedBnplIssuer());
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Verify that the amount extraction is not triggered.
  EXPECT_CALL(amount_extraction_manager(), TriggerCheckoutAmountExtraction)
      .Times(0);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              NotifyOfSuggestionGeneration)
      .Times(0);
#endif

  OnAskForValuesToFill(form, form.fields()[0]);

  // Verify that suggestions are returned as normal.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that `AmountExtractionManager` should not trigger amount extraction if
// there is no credit card suggestion and `BnplManager` is not notified about
// suggestion generation.
TEST_F(BrowserAutofillManagerTest,
       ShouldNotTriggerAmountExtraction_IfNoSuggestion) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillEnableAmountExtraction,
                            features::kAutofillEnableBuyNowPayLaterSyncing,
                            features::kAutofillEnableBuyNowPayLater},
      /*disabled_features=*/{});

  personal_data().test_payments_data_manager().AddBnplIssuer(
      test::GetTestUnlinkedBnplIssuer());
  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Remove all credit cards under testing profile so that there is no
  // suggestion is generated.
  personal_data().test_payments_data_manager().ClearAllLocalData();

  // Verify that the amount extraction is not triggered.
  EXPECT_CALL(amount_extraction_manager(), TriggerCheckoutAmountExtraction)
      .Times(0);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              NotifyOfSuggestionGeneration)
      .Times(0);
#endif

  // Set the value of the trigger field to be longer than 3 characters, so that
  // the "Save and Fill" promo is not shown.
  test_api(form).field(0).set_value(u"1234");
  OnAskForValuesToFill(form, form.fields()[0]);

  // Verify that no suggestion is returned.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Tests that `AmountExtractionManager` should not trigger amount extraction if
// Autofill is disabled and `BnplManager` is not notified about suggestion
// generation.
TEST_F(BrowserAutofillManagerTest,
       ShouldNotTriggerAmountExtraction_IfAutofillDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillEnableAmountExtraction,
                            features::kAutofillEnableBuyNowPayLaterSyncing,
                            features::kAutofillEnableBuyNowPayLater},
      /*disabled_features=*/{});

  personal_data().test_payments_data_manager().AddBnplIssuer(
      test::GetTestUnlinkedBnplIssuer());
  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Disable Autofill.
  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);

  // Verify that the amount extraction is not triggered.
  EXPECT_CALL(amount_extraction_manager(), TriggerCheckoutAmountExtraction)
      .Times(0);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              NotifyOfSuggestionGeneration)
      .Times(0);
#endif

  OnAskForValuesToFill(form, form.fields()[0]);

  // Verify at suggestions are not generated.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Tests that `AmountExtractionManager` should notify the BNPL manager of
// suggestion generation for pay later tabs, but should not trigger amount
// extraction, when suggestions are generated.
TEST_F(BrowserAutofillManagerTest, NotifyOfSuggestionGeneration_PayLaterTabs) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillEnableAmountExtraction,
                            features::kAutofillEnableBuyNowPayLaterSyncing,
                            features::kAutofillEnableBuyNowPayLater,
                            features::kAutofillEnableAiBasedAmountExtraction,
                            features::kAutofillEnablePayNowPayLaterTabs},
      /*disabled_features=*/{});

  personal_data().test_payments_data_manager().AddBnplIssuer(
      test::GetTestUnlinkedBnplIssuer());
  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Test case for credit-card-number field.
  const FormFieldData& card_number_field = form.fields()[1];
  ASSERT_EQ(card_number_field.name(), u"cardnumber");

  DenseSet<MockAmountExtractionManager::EligibleFeature> features = {
      MockAmountExtractionManager::EligibleFeature::kBnpl};
  ON_CALL(amount_extraction_manager(), GetEligibleFeatures)
      .WillByDefault(Return(features));

  // Verify that BNPL manager is notified of suggestion generation, but amount
  // extraction is not triggered.
  EXPECT_CALL(amount_extraction_manager(), TriggerCheckoutAmountExtraction)
      .Times(0);
  EXPECT_CALL(*autofill_manager().GetPaymentsBnplManager(),
              NotifyOfSuggestionGeneration);

  OnAskForValuesToFill(form, card_number_field);

  // Verify that suggestions are returned as normal.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

struct LogAblationTestParams {
  const char* description;
  // Whether any autofillable data is stored.
  bool run_with_data_on_file = true;
  // If true, the credit card owner name field is filled with value that is not
  // a prefix of any stored credit card and then autofill suggestions are
  // queried a second time.
  bool second_query_for_suggestions_with_typed_prefix = false;
  // Whether the form should be submitted before validating the metrics.
  bool submit_form = true;
};

enum class LogAblationFormType {
  kAddress,
  kPayment,
  kMixed,  // address fields followed by payment fields
};

class BrowserAutofillManagerLogAblationTest
    : public BrowserAutofillManagerTest,
      public WithParamInterface<
          std::tuple<LogAblationTestParams, LogAblationFormType>> {};

// Validate that UMA logging works correctly for ablation studies.
INSTANTIATE_TEST_SUITE_P(
    All,
    BrowserAutofillManagerLogAblationTest,
    testing::Combine(
        testing::Values(
            // Test that if autofillable data is stored and the ablation is
            // enabled, we record metrics as expected.
            LogAblationTestParams{.description = "Having data to fill"},
            // Test that if NO autofillable data is stored and the ablation is
            // enabled, we record "UnconditionalAblation" metrics but no
            // "ConditionalAblation" metrics. The latter only recoded on the
            // condition that we have data to fill.
            LogAblationTestParams{.description = "Having NO data to fill",
                                  .run_with_data_on_file = false},
            // In this test we trigger the OnAskForValuesToFill() call twice. By
            // the second time the user has typed a value that is not the prefix
            // of any existing autofill data. This means that autofill would not
            // create any suggestions. We still want to consider this a
            // conditional ablation (the condition to have fillable data on file
            // is met).
            LogAblationTestParams{
                .description = "Typed unknown prefix",
                .second_query_for_suggestions_with_typed_prefix = false},
            // Test that the right events are recorded in case the user
            // interacts with a form but does not submit it.
            LogAblationTestParams{.description = "No form submission",
                                  .submit_form = false}),
        testing::Values(LogAblationFormType::kAddress,
                        LogAblationFormType::kPayment,
                        LogAblationFormType::kMixed)));

TEST_P(BrowserAutofillManagerLogAblationTest, TestLogging) {
  const LogAblationTestParams& params = std::get<0>(GetParam());
  LogAblationFormType form_type = std::get<1>(GetParam());

  SCOPED_TRACE(testing::Message() << params.description << " Form type: "
                                  << static_cast<int>(form_type));

  if (!params.run_with_data_on_file) {
    personal_data().payments_data_manager().ClearAllServerDataForTesting();
    personal_data().test_payments_data_manager().ClearAllLocalData();
    personal_data().test_address_data_manager().ClearProfiles();
  }

  base::test::ScopedFeatureList scoped_feature_list;
  DisableAutofillViaAblation(scoped_feature_list, /*for_addresses=*/true,
                             /*for_credit_cards=*/true);
  base::HistogramTester histogram_tester;

  // Set up our form data. In the kMixed case the form will contain the fields
  // of an address form followed by the fields of fields of a payment form. The
  // triggering for autofill suggestions will happen on an address field in this
  // case.
  FormData form;
  if (form_type == LogAblationFormType::kAddress ||
      form_type == LogAblationFormType::kMixed) {
    form = CreateTestAddressFormData();
  }
  if (form_type == LogAblationFormType::kPayment ||
      form_type == LogAblationFormType::kMixed) {
    AppendTestCreditCardFormData(&form, /*is_https=*/true,
                                 /*use_month_type=*/false);
  }
  FormsSeen({form});

  // Simulate retrieving autofill suggestions with the first field as a trigger
  // script. This should emit signals that lead to recorded metrics later on.
  FormFieldData& field = test_api(form).field(0);

  if (!params.run_with_data_on_file) {
    // Set the field value to > 3 characters to suppress the "Save and Fill"
    // promo, ensuring that NO suggestions are generated.
    field.set_value(u"1234");
  }

  OnAskForValuesToFill(form, field);

  // Simulate user typing into field (due to the ablation we would not fill).
  field.set_value(u"Unknown User");
  autofill_manager().OnTextFieldValueChanged(
      form, field.global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());

  if (params.second_query_for_suggestions_with_typed_prefix) {
    // Do another lookup. We won't have any suggestions because they would not
    // be compatible with the "Unknown User" username.
    OnAskForValuesToFill(form, field);
  }

  // Advance time and possibly submit the form.
  base::TimeDelta time_delta = base::Seconds(42);
  FastForwardBy(time_delta);
  if (params.submit_form) {
    FormSubmitted(form);
  }

  // Flush FormEventLoggers.
  autofill_client().GetAutofillDriverFactory().Reset(autofill_driver());

  // Validate the recorded metrics.
  std::string form_type_str = (form_type == LogAblationFormType::kAddress ||
                               form_type == LogAblationFormType::kMixed)
                                  ? "Address"
                                  : "CreditCard";

  // If data was on file, we expect conditional ablation metrics.
  if (params.run_with_data_on_file) {
    histogram_tester.ExpectUniqueSample(
        "Autofill.Ablation.FormSubmissionAfterInteraction." + form_type_str +
            ".ConditionalAblation",
        /*sample=*/params.submit_form ? 1 : 0,
        /*expected_bucket_count=*/1);
  } else {
    histogram_tester.ExpectTotalCount(
        "Autofill.Ablation.FormSubmissionAfterInteraction." + form_type_str +
            ".ConditionalAblation",
        /*expected_count=*/0);
  }
  // Only if data was on file an a submission happened, we can record the
  // duration from interaction to submission.
  if (params.run_with_data_on_file && params.submit_form) {
    histogram_tester.ExpectUniqueTimeSample(
        "Autofill.Ablation.FillDurationSinceInteraction." + form_type_str +
            ".ConditionalAblation",
        time_delta,
        /*expected_bucket_count=*/1);
  } else {
    histogram_tester.ExpectTotalCount(
        "Autofill.Ablation.FillDurationSinceInteraction." + form_type_str +
            ".ConditionalAblation",
        /*expected_count=*/0);
  }
  // The unconditional ablation metrics should always be logged as this the
  // ablation study is always enabled.
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ablation.FormSubmissionAfterInteraction." + form_type_str +
          ".UnconditionalAblation",
      /*sample=*/params.submit_form ? 1 : 0,
      /*expected_bucket_count=*/1);
  // Expect a time from interaction to submission the form was submitted.
  if (params.submit_form) {
    histogram_tester.ExpectUniqueTimeSample(
        "Autofill.Ablation.FillDurationSinceInteraction." + form_type_str +
            ".UnconditionalAblation",
        time_delta,
        /*expected_bucket_count=*/1);
  } else {
    histogram_tester.ExpectTotalCount(
        "Autofill.Ablation.FillDurationSinceInteraction." + form_type_str +
            ".UnconditionalAblation",
        /*expected_count=*/0);
  }

  // Ensure that no metrics are recorded for the complementary form type.
  // I.e. if the trigger element is of an address form, the credit card form
  // should have no metrics.
  std::string complementary_form_type_str =
      (form_type == LogAblationFormType::kAddress ||
       form_type == LogAblationFormType::kMixed)
          ? "CreditCard"
          : "Address";
  for (const char* metric :
       {"FormSubmissionAfterInteraction", "FillDurationSinceInteraction"}) {
    for (const char* ablation_type :
         {"UnconditionalAblation", "ConditionalAblation"}) {
      histogram_tester.ExpectTotalCount(
          base::StrCat({"Autofill.Ablation.", metric, ".",
                        complementary_form_type_str, ".", ablation_type}),
          /*expected_count=*/0);
    }
  }
}

// Ensures that if autofill is disabled but the password manager is enabled,
// Autofill still performs a lookup to the server.
TEST_F(BrowserAutofillManagerTest,
       OnFormsSeen_AutofillDisabledPasswordManagerEnabled) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);
  autofill_client().SetAutofillProfileEnabled(false);
  // If the password manager is enabled, that's enough to parse the form.
  EXPECT_CALL(crowdsourcing_manager(), StartQueryRequest).Times(AnyNumber());
  EXPECT_CALL(crowdsourcing_manager(),
              StartQueryRequest(
                  ElementsAre(FormHasRendererId(form.renderer_id())), _, _));
  FormsSeen({form});
}

TEST_F(BrowserAutofillManagerTest,
       OnCreditCardFetchedSuccessfully_LocalCreditCard) {
  const CreditCard local_card = test::GetCreditCard();
  EXPECT_CALL(cc_access_manager(), FetchCreditCard)
      .WillOnce(base::test::RunOnceCallback<2>(local_card));
  EXPECT_CALL(payments_autofill_client(), OnCardDataAvailable).Times(0);

  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard,
      &local_card, AutofillTriggerSource::kPopup,
      /*require_user_confirmation=*/false, /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();
}

TEST_F(BrowserAutofillManagerTest,
       OnCreditCardFetchedSuccessfully_ServerCreditCard) {
  const CreditCard server_card = test::GetMaskedServerCard();
  EXPECT_CALL(cc_access_manager(), FetchCreditCard)
      .WillOnce(base::test::RunOnceCallback<2>(server_card));
  EXPECT_CALL(payments_autofill_client(), OnCardDataAvailable).Times(0);

  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard,
      &server_card, AutofillTriggerSource::kPopup,
      /*require_user_confirmation=*/false, /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();
}

TEST_F(BrowserAutofillManagerTest,
       OnCreditCardFetchedSuccessfully_VirtualCreditCard) {
  const CreditCard filled_card = test::WithCvc(test::GetVirtualCard());
  using Options = FilledCardInformationBubbleOptions;
  EXPECT_CALL(cc_access_manager(), FetchCreditCard)
      .WillOnce(base::test::RunOnceCallback<2>(filled_card));
  EXPECT_CALL(
      payments_autofill_client(),
      OnCardDataAvailable(
          AllOf(Field(&Options::masked_card_name,
                      filled_card.CardNameForAutofillDisplay()),
                Field(&Options::masked_card_number_last_four,
                      filled_card.ObfuscatedNumberWithVisibleLastFourDigits()),
                Field(&Options::cvc, filled_card.cvc()),
                Field(&Options::filled_card, filled_card)),
          _));

  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard,
      &filled_card, AutofillTriggerSource::kPopup,
      /*require_user_confirmation=*/false, /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(BrowserAutofillManagerTest, FillOrPreviewForm_CreditCard_Bnpl) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);

  CreditCard bnpl_virtual_card = test::GetVirtualCard();
  bnpl_virtual_card.set_issuer_id(
      ConvertToBnplIssuerIdString(BnplIssuer::IssuerId::kBnplAffirm));
  bnpl_virtual_card.set_is_bnpl_card(/*is_bnpl_card=*/true);

  TestPaymentsDataManager& test_paydm = static_cast<TestPaymentsDataManager&>(
      payments_autofill_client().GetPaymentsDataManager());
  test_paydm.AddBnplIssuer(test::GetTestLinkedBnplIssuer());

  prefs::SetAutofillBnplEnabled(autofill_client().GetPrefs(), true);

  EXPECT_CALL(cc_access_manager(), FetchCreditCard).Times(0);

  using Options = FilledCardInformationBubbleOptions;
  EXPECT_CALL(payments_autofill_client(),
              OnCardDataAvailable(
                  AllOf(Field(&Options::masked_card_name,
                              bnpl_virtual_card.CardNameForAutofillDisplay()),
                        Field(&Options::masked_card_number_last_four,
                              bnpl_virtual_card
                                  .ObfuscatedNumberWithVisibleLastFourDigits()),
                        Field(&Options::cvc, bnpl_virtual_card.cvc()),
                        Field(&Options::filled_card, bnpl_virtual_card)),
                  _));

  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard,
      &bnpl_virtual_card, AutofillTriggerSource::kPopup,
      /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(BrowserAutofillManagerTest,
       OnCreditCardFetchedSuccessfully_CardInfoRetrievalEnrolledCard) {
  CreditCard filled_card = test::WithCvc(test::GetFullServerCard());
  filled_card.set_card_info_retrieval_enrollment_state(
      CreditCard::CardInfoRetrievalEnrollmentState::kRetrievalEnrolled);
  using Options = FilledCardInformationBubbleOptions;
  EXPECT_CALL(cc_access_manager(), FetchCreditCard)
      .WillOnce(base::test::RunOnceCallback<2>(filled_card));
  EXPECT_CALL(
      payments_autofill_client(),
      OnCardDataAvailable(
          AllOf(Field(&Options::masked_card_name,
                      filled_card.CardNameForAutofillDisplay()),
                Field(&Options::masked_card_number_last_four,
                      filled_card.ObfuscatedNumberWithVisibleLastFourDigits()),
                Field(&Options::cvc, filled_card.cvc()),
                Field(&Options::filled_card, filled_card)),
          _));

  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  CreditCard card = test::GetMaskedServerCard();
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard, &card,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();
}

// BNPL suggestion is limited to Windows, macOS, Linux, and ChromeOS.
// Therefore, the system will only check for supported BNPL issuers on these
// platforms.
// TODO(crbug.com/401370610): Update when BNPL is launched to other platform.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Tests that, in the BNPL flow, a VCN is not fetched again due to prior
// authorization.
TEST_F(BrowserAutofillManagerTest,
       ShouldFetchCreditCard_VcnNotFetchedForSupportedBnplIssuer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  BnplIssuer issuer = test::GetTestLinkedBnplIssuer();
  CreditCard credit_card = test::GetVirtualCard();
  credit_card.set_issuer_id(ConvertToBnplIssuerIdString(issuer.issuer_id()));
  credit_card.set_is_bnpl_card(/*is_bnpl_card=*/true);
  test_api(autofill_client().GetPersonalDataManager().payments_data_manager())
      .AddBnplIssuer(issuer);

  EXPECT_CALL(cc_access_manager(), FetchCreditCard).Times(0);

  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields().front().global_id(), FillingProduct::kCreditCard,
      &credit_card, AutofillTriggerSource::kPopup,
      /*require_user_confirmation=*/false, /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

// Test that the importing logic is called on form submit.
TEST_F(BrowserAutofillManagerTest, FormSubmitted_FormDataImporter) {
  TestAddressDataManager& adm = personal_data().test_address_data_manager();
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Fill the form.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);
  AutofillProfile filled_profile = *adm.GetProfileByGUID(kElvisProfileGuid);

  // Remove the filled profile and simulate form submission. Since the
  // `personal_data()`'s auto accept imports for testing is enabled, expect
  // that the profile is imported again.
  adm.ClearProfiles();
  ASSERT_TRUE(adm.GetProfiles().empty());
  FormSubmitted(response_data);
  // Since the imported profile has a random GUID, AutofillProfile::operator==
  // cannot be used.
  ASSERT_EQ(adm.GetProfiles().size(), 1u);
  EXPECT_TRUE(adm.GetProfiles()[0]->Compare(filled_profile));
}

TEST_F(BrowserAutofillManagerTest, FormEvents_NotifiesSaveAndFillManager) {
  EXPECT_CALL(*payments_autofill_client().GetSaveAndFillManager(),
              LogCreditCardFormFilled());
  EXPECT_CALL(*payments_autofill_client().GetSaveAndFillManager(),
              LogCreditCardFormSubmitted());
  EXPECT_CALL(*payments_autofill_client().GetSaveAndFillManager(),
              MaybeAddStrikeForSaveAndFill());

  payments_autofill_client().SetAutofillPaymentMethodsEnabled(true);
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  // Create a card and add it to the PDM.
  personal_data().test_payments_data_manager().ClearCreditCards();
  CreditCard card = test::GetCreditCard();
  personal_data().payments_data_manager().AddCreditCard(card);
  const CreditCard* pdm_card =
      personal_data().payments_data_manager().GetCreditCardByGUID(card.guid());
  ASSERT_TRUE(pdm_card);

  FormData filled_form =
      AutofillFormAndGetResults(form, form.fields()[0], pdm_card->guid(),
                                AutofillTriggerSource::kCreditCardSaveAndFill);
  FormSubmitted(filled_form);
}

TEST_F(BrowserAutofillManagerTest,
       SaveAndFillSuggestionShownTwice_NotifiesManagerTwice) {
  EXPECT_CALL(*payments_autofill_client().GetSaveAndFillManager(),
              OnSuggestionOffered())
      .Times(2);

  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  DidShowSuggestions(form, /*field_index=*/0,
                     SuggestionType::kSaveAndFillCreditCardEntry);
  DidShowSuggestions(form, /*field_index=*/0,
                     SuggestionType::kSaveAndFillCreditCardEntry);
}

TEST_F(BrowserAutofillManagerTest, SuggestionGenerationTimingMetric) {
  base::HistogramTester histogram_tester;

  personal_data().test_address_data_manager().AddProfile(
      test::GetFullProfile());
  FormData form = test::CreateTestAddressFormData();
  FormsSeen({form});

  autofill_manager().OnAskForValuesToFill(
      form, form.fields()[0].global_id(), gfx::Rect(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked, std::nullopt,
      AutofillManagerTestApi::pass_key());

  // Verify the metric was recorded exactly once.
  histogram_tester.ExpectTotalCount("Autofill.Timing.SuggestionGeneration2", 1);
}

// Test the field log events at the form submission.
// TODO(crbug.com/40100455): Move those tests out of this file.
class BrowserAutofillManagerWithLogEventsTest
    : public BrowserAutofillManagerTest {
 protected:
  std::vector<AutofillField::FieldLogEventType> ToFieldTypeEvents(
      const AutofillField& field,
      size_t field_signature_rank = 1) {
    std::vector<AutofillField::FieldLogEventType> expected_events;
    expected_events.push_back(HeuristicPredictionFieldLogEvent{
        .field_type = field.heuristic_type(),
        .heuristic_source = GetActiveHeuristicSource(),
        .is_active_heuristic_source = true,
        .rank_in_field_signature_group = field_signature_rank,
    });
    // Rationalization.
    expected_events.push_back(RationalizationFieldLogEvent{
        .field_type = field.heuristic_type(),
        .section_id = 1,
        .type_changed = false,
    });
    return expected_events;
  }

  // n = 1 means the first instance.
  template <class T>
  const T* FindNthEventOfType(
      const std::vector<AutofillField::FieldLogEventType>& events,
      size_t n) {
    // |count| represents the number of events of type T having been seen so
    // far.
    size_t count = 0;
    for (const auto& event : events) {
      if (const T* log_event = std::get_if<T>(&event)) {
        ++count;
        if (count == n) {
          return log_event;
        }
      }
    }
    return nullptr;
  }

  template <class T>
  size_t CountEventOfType(
      const std::vector<AutofillField::FieldLogEventType>& events) {
    return std::ranges::count_if(events, [](const auto& event) {
      return std::holds_alternative<T>(event);
    });
  }

  template <class T>
  const T* FindFirstEventOfType(
      const std::vector<AutofillField::FieldLogEventType>& events) {
    return FindNthEventOfType<T>(events, 1);
  }

 private:
  base::AutoReset<int> sampling_override_ =
      autofill_metrics::SetUkmSamplingRateForTesting(100);
};

// Test that we record TriggerFillFieldLogEvent for the field we click to show
// the autofill suggestion and FillFieldLogEvent for every field in the form.
TEST_F(BrowserAutofillManagerWithLogEventsTest, LogEventsAtFormSubmitted) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Fill the form.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);

  // Simulate form submission.
  FormSubmitted(response_data);

  auto [form_structure, autofill_field] = GetCachedFormAndField(
      form.global_id(), form.fields().front().global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_TRUE(autofill_field);

  const std::vector<AutofillField::FieldLogEventType> focus_field_log_events =
      autofill_field->field_log_events();
  ASSERT_EQ(u"First Name", autofill_field->label());
  const TriggerFillFieldLogEvent* trigger_fill_field_log_event =
      FindFirstEventOfType<TriggerFillFieldLogEvent>(focus_field_log_events);
  ASSERT_TRUE(trigger_fill_field_log_event);

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);

    if (autofill_field_ptr->label() == u"First Name") {
      // The "First Name" field is the trigger field, so it contains the
      // TriggerFillFieldLogEvent followed by a FillFieldLogEvent.
      expected_events.push_back(TriggerFillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event->fill_event_id,
          .data_type = FillDataType::kAutofillProfile,
          .associated_country_code = "US",
          .timestamp = base::Time::Now()});
    }
    // All filled fields share the same expected FillFieldLogEvent.
    // The first TriggerFillFieldLogEvent determines the fill_event_id for
    // all following FillFieldLogEvents.
    expected_events.push_back(FillFieldLogEvent{
        .fill_event_id = trigger_fill_field_log_event->fill_event_id,
        .had_value_before_filling = OptionalBoolean::kFalse,
        .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
        .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
        .had_value_after_filling = OptionalBoolean::kTrue,
        .filling_prevented_by_iframe_security_policy = OptionalBoolean::kFalse,
    });
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record FillFieldLogEvents correctly after autofill when the
// field has nothing to fill or the field contains a user typed value already.
TEST_F(BrowserAutofillManagerWithLogEventsTest,
       LogEventsFillPartlyManuallyFilledForm) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Michael will be overridden with Elvis because Autofill is triggered from
  // the first field.
  test_api(form).field(0).set_value(u"Michael");
  test_api(form).field(0).set_properties_mask(
      form.fields()[0].properties_mask() | kUserTyped);

  // Jackson will be preserved, only override the first field.
  test_api(form).field(2).set_value(u"Jackson");
  test_api(form).field(2).set_properties_mask(
      form.fields()[2].properties_mask() | kUserTyped);

  // Fill the address data.
  TestAddressFillData address_fill_data(
      "Buddy", "Aaron", "Holly", "3734 Elvis Presley Blvd.", "Apt. 10",
      "Memphis", "Tennessee", "38116", "United States", "US", /*phone=*/"",
      /*email=*/"", "RCA");
  AutofillProfile profile1 = FillDataToAutofillProfile(address_fill_data);
  profile1.set_guid(MakeGuid(100));
  personal_data().address_data_manager().AddProfile(profile1);
  FormData response_data =
      AutofillFormAndGetResults(form, *form.fields().begin(), MakeGuid(100));

  TestAddressFillData expected_address_fill_data = address_fill_data;
  expected_address_fill_data.last = "Jackson";
  ExpectFilledForm(response_data, expected_address_fill_data,
                   /*card_fill_data=*/std::nullopt);

  auto [form_structure, autofill_field] = GetCachedFormAndField(
      form.global_id(), form.fields().front().global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_TRUE(autofill_field);

  const std::vector<AutofillField::FieldLogEventType>& focus_field_log_events =
      autofill_field->field_log_events();
  ASSERT_EQ(u"First Name", autofill_field->label());
  const TriggerFillFieldLogEvent* trigger_fill_field_log_event =
      FindFirstEventOfType<TriggerFillFieldLogEvent>(focus_field_log_events);
  ASSERT_TRUE(trigger_fill_field_log_event);

  // The first TriggerFillFieldLogEvent determines the fill_event_id for
  // all following FillFieldLogEvents.
  FillEventId fill_event_id = trigger_fill_field_log_event->fill_event_id;
  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);

    if (autofill_field_ptr->label() == u"First Name") {
      // The "First Name" field is the trigger field, so it contains the
      // TriggerFillFieldLogEvent followed by a FillFieldLogEvent.
      expected_events.push_back(
          TriggerFillFieldLogEvent{.fill_event_id = fill_event_id,
                                   .data_type = FillDataType::kAutofillProfile,
                                   .associated_country_code = "US",
                                   .timestamp = base::Time::Now()});
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = fill_event_id,
          .had_value_before_filling = OptionalBoolean::kTrue,
          .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
          .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kFalse,
      });
    } else if (autofill_field_ptr->label() == u"Phone Number" ||
               autofill_field_ptr->label() == u"Email") {
      // Not filled because the address profile contained no data to fill.
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = fill_event_id,
          .had_value_before_filling = OptionalBoolean::kFalse,
          .autofill_skipped_status = FieldFillingSkipReason::kNoValueToFill,
          .was_autofilled_before_security_policy = OptionalBoolean::kFalse,
          .had_value_after_filling = OptionalBoolean::kFalse,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kUndefined,
      });
    } else if (autofill_field_ptr->label() == u"Last Name") {
      // Not filled because the field contained a user typed value already.
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = fill_event_id,
          .had_value_before_filling = OptionalBoolean::kTrue,
          .autofill_skipped_status = FieldFillingSkipReason::kUserFilledFields,
          .was_autofilled_before_security_policy = OptionalBoolean::kFalse,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kUndefined,
      });
    } else {
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = fill_event_id,
          .had_value_before_filling = OptionalBoolean::kFalse,
          .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
          .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kFalse,
      });
    }
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record FillFieldLogEvents after filling a form twice, the first
// time some field values are missing when autofilling.
TEST_F(BrowserAutofillManagerWithLogEventsTest, LogEventsAtRefillForm) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  std::vector<FormData> forms(1, form);
  FormsSeen(forms);

  // First fill the address data which does not have email and phone number.
  TestAddressFillData address_fill_data(
      "Buddy", "Aaron", "Holly", "3734 Elvis Presley Blvd.", "Apt. 10",
      "Memphis", "Tennessee", "38116", "United States", "US", /*phone=*/"",
      /*email=*/"", "RCA");
  AutofillProfile profile1 = FillDataToAutofillProfile(address_fill_data);
  profile1.set_guid(MakeGuid(100));
  personal_data().address_data_manager().AddProfile(profile1);
  FormData response_data =
      AutofillFormAndGetResults(form, *form.fields().begin(), MakeGuid(100));

  TestAddressFillData expected_address_fill_data = address_fill_data;
  ExpectFilledForm(response_data, expected_address_fill_data,
                   /*card_fill_data=*/std::nullopt);

  // Refill the address data with all the field values.
  response_data = AutofillFormAndGetResults(
      response_data, *response_data.fields().begin(), kElvisProfileGuid);

  expected_address_fill_data.first = "Elvis";
  expected_address_fill_data.phone = "2345678901";
  expected_address_fill_data.email = "theking@gmail.com";
  ExpectFilledForm(response_data, expected_address_fill_data,
                   /*card_fill_data=*/std::nullopt);

  auto [form_structure, autofill_field] = GetCachedFormAndField(
      form.global_id(), form.fields().front().global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_TRUE(autofill_field);

  const std::vector<AutofillField::FieldLogEventType>& focus_field_log_events =
      autofill_field->field_log_events();
  ASSERT_EQ(u"First Name", autofill_field->label());
  const TriggerFillFieldLogEvent* trigger_fill_field_log_event1 =
      FindNthEventOfType<TriggerFillFieldLogEvent>(focus_field_log_events, 1);
  ASSERT_TRUE(trigger_fill_field_log_event1);
  const TriggerFillFieldLogEvent* trigger_fill_field_log_event2 =
      FindNthEventOfType<TriggerFillFieldLogEvent>(focus_field_log_events, 2);
  ASSERT_TRUE(trigger_fill_field_log_event2);

  // The first TriggerFillFieldLogEvent determines the fill_event_id for
  // all following FillFieldLogEvents.
  FillFieldLogEvent expected_fill_field_log_event1{
      .fill_event_id = trigger_fill_field_log_event1->fill_event_id,
      .had_value_before_filling = OptionalBoolean::kFalse,
      .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
      .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
      .had_value_after_filling = OptionalBoolean::kTrue,
      .filling_prevented_by_iframe_security_policy = OptionalBoolean::kFalse,
  };

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);

    if (autofill_field_ptr->label() == u"First Name") {
      // The "First Name" field is the trigger field, so it contains the
      // TriggerFillFieldLogEvent followed by a FillFieldLogEvent.
      expected_events.push_back(TriggerFillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event1->fill_event_id,
          .data_type = FillDataType::kAutofillProfile,
          .associated_country_code = "US",
          .timestamp = base::Time::Now()});
      expected_events.push_back(expected_fill_field_log_event1);
      expected_events.push_back(TriggerFillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event2->fill_event_id,
          .data_type = FillDataType::kAutofillProfile,
          .associated_country_code = "US",
          .timestamp = base::Time::Now()});
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event2->fill_event_id,
          .had_value_before_filling = OptionalBoolean::kTrue,
          .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
          .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kFalse});
    } else if (autofill_field_ptr->label() == u"Phone Number" ||
               autofill_field_ptr->label() == u"Email") {
      FillFieldLogEvent expected_event = expected_fill_field_log_event1;
      expected_event.was_autofilled_before_security_policy =
          OptionalBoolean::kFalse;
      expected_event.had_value_after_filling = OptionalBoolean::kFalse;
      expected_event.filling_prevented_by_iframe_security_policy =
          OptionalBoolean::kUndefined;
      expected_event.autofill_skipped_status =
          FieldFillingSkipReason::kNoValueToFill;
      expected_events.push_back(expected_event);
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event2->fill_event_id,
          .had_value_before_filling = OptionalBoolean::kFalse,
          .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
          .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kFalse});
    } else {
      expected_events.push_back(expected_fill_field_log_event1);
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event2->fill_event_id,
          .had_value_before_filling = OptionalBoolean::kTrue,
          .autofill_skipped_status = FieldFillingSkipReason::kAlreadyAutofilled,
          .was_autofilled_before_security_policy = OptionalBoolean::kFalse,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kUndefined});
    }
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record user typing log event correctly after autofill.
TEST_F(BrowserAutofillManagerWithLogEventsTest, LogEventsAtUserTypingInField) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  std::vector<FormData> forms(1, form);
  FormsSeen(forms);

  // Fill the form.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);

  FormFieldData& field = test_api(form).field(0);
  // Simulate editing the first field.
  field.set_value(u"Michael");
  autofill_manager().OnTextFieldValueChanged(
      form, field.global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());

  // Simulate form submission.
  FormSubmitted(response_data);

  auto [form_structure, autofill_field] = GetCachedFormAndField(
      form.global_id(), form.fields().front().global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_TRUE(autofill_field);

  const std::vector<AutofillField::FieldLogEventType>& focus_field_log_events =
      autofill_field->field_log_events();
  ASSERT_EQ(u"First Name", autofill_field->label());
  const TriggerFillFieldLogEvent* trigger_fill_field_log_event =
      FindFirstEventOfType<TriggerFillFieldLogEvent>(focus_field_log_events);
  ASSERT_TRUE(trigger_fill_field_log_event);

  // All filled fields share the same expected FillFieldLogEvent.
  // The first TriggerFillFieldLogEvent determines the fill_event_id for
  // all following FillFieldLogEvents.
  FillFieldLogEvent expected_fill_field_log_event{
      .fill_event_id = trigger_fill_field_log_event->fill_event_id,
      .had_value_before_filling = OptionalBoolean::kFalse,
      .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
      .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
      .had_value_after_filling = OptionalBoolean::kTrue,
      .filling_prevented_by_iframe_security_policy = OptionalBoolean::kFalse,
  };

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);

    if (autofill_field_ptr->label() == u"First Name") {
      // The "First Name" field is the trigger field, so it contains the
      // TriggerFillFieldLogEvent followed by a FillFieldLogEvent.
      expected_events.push_back(TriggerFillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event->fill_event_id,
          .data_type = FillDataType::kAutofillProfile,
          .associated_country_code = "US",
          .timestamp = base::Time::Now()});
      expected_events.push_back(expected_fill_field_log_event);
      expected_events.push_back(TypingFieldLogEvent{
          .has_value_after_typing = OptionalBoolean::kTrue,
      });
    } else {
      expected_events.push_back(expected_fill_field_log_event);
    }
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record field log events correctly when the user touches to fill
// and fills the credit card form with a suggestion.
TEST_F(BrowserAutofillManagerWithLogEventsTest,
       LogEventsAutofillSuggestionsOrTouchToFill) {
  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  const FormFieldData& field = form.fields()[0];

  // Touch the field of "Name on Card" and autofill suggestion is shown.
  EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill)
      .WillOnce(Return(false));
  TryToShowTouchToFill(form, field, /*form_element_was_clicked=*/true);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  // Fill the form by triggering the suggestion from "Name on Card" field.
  FormData response_data =
      AutofillFormAndGetResults(form, *form.fields().begin(), MakeGuid(4));
  ExpectFilledCreditCardFormElvis(response_data, /*has_address_fields=*/false);

  // Simulate form submission.
  FormSubmitted(response_data);

  auto [form_structure, autofill_field] = GetCachedFormAndField(
      form.global_id(), form.fields().front().global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_TRUE(autofill_field);

  const std::vector<AutofillField::FieldLogEventType>& focus_field_log_events =
      autofill_field->field_log_events();
  ASSERT_EQ(u"Name on Card", autofill_field->label());
  const TriggerFillFieldLogEvent* trigger_fill_field_log_event =
      FindFirstEventOfType<TriggerFillFieldLogEvent>(focus_field_log_events);
  ASSERT_TRUE(trigger_fill_field_log_event);

  // All filled fields share the same expected FillFieldLogEvent.
  // The first TriggerFillFieldLogEvent determines the fill_event_id for
  // all following FillFieldLogEvents.
  FillFieldLogEvent expected_fill_field_log_event{
      .fill_event_id = trigger_fill_field_log_event->fill_event_id,
      .had_value_before_filling = OptionalBoolean::kFalse,
      .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
      .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
      .had_value_after_filling = OptionalBoolean::kTrue,
      .filling_prevented_by_iframe_security_policy = OptionalBoolean::kFalse,
  };

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);

    if (autofill_field_ptr->label() == u"Name on Card") {
      // The "Name on Card" field gets focus and shows a suggestion so it
      // contains the AskForValuesToFillFieldLogEvent.
      expected_events.push_back(AskForValuesToFillFieldLogEvent{
          .has_suggestion = OptionalBoolean::kTrue,
          .suggestion_is_shown = OptionalBoolean::kTrue,
      });
      expected_events.push_back(TriggerFillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event->fill_event_id,
          .data_type = FillDataType::kCreditCard,
          .associated_country_code = "",
          .timestamp = base::Time::Now()});
      // The "Name on Card" field is the trigger field, so it contains the
      // TriggerFillFieldLogEvent followed by a FillFieldLogEvent.
      expected_events.push_back(expected_fill_field_log_event);
    } else if (autofill_field_ptr->label() == u"CVC") {
      // CVC field is not autofilled.
      expected_events.push_back(FillFieldLogEvent{
          .fill_event_id = trigger_fill_field_log_event->fill_event_id,
          .had_value_before_filling = OptionalBoolean::kFalse,
          .autofill_skipped_status = FieldFillingSkipReason::kNoValueToFill,
          .was_autofilled_before_security_policy = OptionalBoolean::kFalse,
          .had_value_after_filling = OptionalBoolean::kFalse,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kUndefined,
      });
    } else {
      expected_events.push_back(expected_fill_field_log_event);
    }
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record AutocompleteAttributeFieldLogEvent for the fields with
// autocomplete attributes in the form.
TEST_F(BrowserAutofillManagerWithLogEventsTest,
       LogEventsOnAutocompleteAttributeField) {
  // Set up our form data.
  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FIRST, .autocomplete_attribute = "given-name"},
           {.role = NAME_LAST, .autocomplete_attribute = "family-name"},
           {.role = NAME_MIDDLE},
           {.role = EMAIL_ADDRESS, .autocomplete_attribute = "unrecognized"}}});

  // Simulate having seen this form on page load.
  auto form_structure_instance = std::make_unique<FormStructure>(form);
  FormStructure* form_structure = form_structure_instance.get();
  const RegexPredictions regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure->fields());
  form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                               LanguageCode(""), nullptr);
  test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure_instance));

  // Simulate form submission.
  FormSubmitted(form);

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);
    if (autofill_field_ptr->label() != u"Middle name") {
      expected_events.insert(expected_events.begin(),
                             AutocompleteAttributeFieldLogEvent{
                                 .html_type = autofill_field_ptr->html_type(),
                                 .html_mode = HtmlFieldMode::kNone,
                                 .rank_in_field_signature_group = 1,
                             });
    }
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record field log events correctly for autofill crowdsourced
// server prediction.
TEST_F(BrowserAutofillManagerWithLogEventsTest,
       LogEventsParseQueryResponseServerPrediction) {
  // Set up our form data.
  FormData form =
      test::GetFormData({.fields = {{.role = NAME_FULL},
                                    {.role = ADDRESS_HOME_STREET_ADDRESS},
                                    {.role = ADDRESS_HOME_CITY},
                                    {.role = ADDRESS_HOME_STATE},
                                    {.role = ADDRESS_HOME_ZIP}}});

  // Simulate having seen this form on page load.
  auto form_structure_instance = std::make_unique<FormStructure>(form);
  FormStructure* form_structure = form_structure_instance.get();
  const RegexPredictions regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure->fields());
  form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                               LanguageCode(""), nullptr);
  test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure_instance));

  // Make API response with suggestions.
  AutofillQueryResponse response;
  AutofillQueryResponse::FormSuggestion* form_suggestion;
  // Set suggestions for form.
  form_suggestion = response.add_form_suggestions();
  AddFieldPredictionsToForm(
      form.fields()[0],
      {CreateFieldPrediction(NAME_FIRST,
                             FieldPrediction::SOURCE_AUTOFILL_DEFAULT),
       CreateFieldPrediction(USERNAME,
                             FieldPrediction::SOURCE_PASSWORDS_DEFAULT)},
      form_suggestion);
  AddFieldPredictionsToForm(
      form.fields()[1],
      {CreateFieldPrediction(ADDRESS_HOME_LINE1,
                             FieldPrediction::SOURCE_OVERRIDE)},
      form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[2], ADDRESS_HOME_CITY,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[3], ADDRESS_HOME_STATE,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[4], ADDRESS_HOME_ZIP,
                                 form_suggestion);

  std::string response_string;
  ASSERT_TRUE(response.SerializeToString(&response_string));
  // Query autofill server for the field type prediction.
  test_api(autofill_manager())
      .OnLoadedServerPredictions(base::Base64Encode(response_string),
                                 test::GetEncodedSignatures(*form_structure),
                                 {form});
  std::vector<FieldType> types{NAME_FIRST, ADDRESS_HOME_LINE1,
                               ADDRESS_HOME_CITY, ADDRESS_HOME_STATE,
                               ADDRESS_HOME_ZIP};
  for (size_t i = 0; i < types.size(); ++i) {
    EXPECT_THAT(form_structure->field(i)->Type().GetTypes(),
                ElementsAre(types[i]));
  }

  // Simulate form submission.
  FormSubmitted(form);

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr);
    // The autofill server applies two predictions on the "Name" field.
    std::optional<FieldType> server_type2 =
        autofill_field_ptr->label() == u"Name"
            ? std::optional<FieldType>(USERNAME)
            : std::nullopt;
    FieldPrediction::Source prediction_source2 =
        autofill_field_ptr->label() == u"Name"
            ? FieldPrediction::SOURCE_PASSWORDS_DEFAULT
            : FieldPrediction::SOURCE_UNSPECIFIED;
    // The server prediction overrides the type predicted by local heuristic on
    // the field of label "Street address".
    bool server_type_prediction_is_override =
        autofill_field_ptr->label() == u"Street address" ? true : false;
    expected_events.push_back(ServerPredictionFieldLogEvent{
        .server_type1 = autofill_field_ptr->server_type(),
        .prediction_source1 =
            autofill_field_ptr->server_predictions()[0].source(),
        .server_type2 = server_type2,
        .prediction_source2 = prediction_source2,
        .server_type_prediction_is_override =
            server_type_prediction_is_override,
        .rank_in_field_signature_group = 1,
    });
    // Rationalization.
    expected_events.push_back(RationalizationFieldLogEvent{
        .field_type = autofill_field_ptr->server_type(),
        .section_id = 1,
        .type_changed = false,
    });
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record field log events correctly for rationalization when
// there are two address fields.
TEST_F(BrowserAutofillManagerWithLogEventsTest,
       LogEventsRationalizationTwoAddresses) {
  // Set up our form data.
  FormData form =
      test::GetFormData({.fields = {{.role = NAME_FULL},
                                    {.role = ADDRESS_HOME_STREET_ADDRESS},
                                    {.role = ADDRESS_HOME_STREET_ADDRESS},
                                    {.role = ADDRESS_HOME_CITY}}});

  // Simulate having seen this form on page load.
  auto form_structure_instance = std::make_unique<FormStructure>(form);
  FormStructure* form_structure = form_structure_instance.get();
  const RegexPredictions regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure->fields());
  form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                               LanguageCode(""), nullptr);
  test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure_instance));

  // Make API response with suggestions.
  AutofillQueryResponse response;
  AutofillQueryResponse::FormSuggestion* form_suggestion;
  // Set suggestions for form.
  form_suggestion = response.add_form_suggestions();
  std::vector<FieldType> server_types{NAME_FULL, ADDRESS_HOME_STREET_ADDRESS,
                                      ADDRESS_HOME_STREET_ADDRESS,
                                      ADDRESS_HOME_CITY};
  for (size_t i = 0; i < server_types.size(); ++i) {
    test::AddFieldPredictionToForm(form.fields()[i], server_types[i],
                                   form_suggestion);
  }

  std::string response_string;
  ASSERT_TRUE(response.SerializeToString(&response_string));
  // Query autofill server for the field type prediction.
  test_api(autofill_manager())
      .OnLoadedServerPredictions(base::Base64Encode(response_string),
                                 test::GetEncodedSignatures(*form_structure),
                                 {form});
  std::vector<FieldType> overall_types{NAME_FULL, ADDRESS_HOME_LINE1,
                                       ADDRESS_HOME_LINE2, ADDRESS_HOME_CITY};
  for (size_t i = 0; i < server_types.size(); ++i) {
    EXPECT_EQ(overall_types[i],
              form_structure->field(i)->Type().GetAddressType());
  }

  // Simulate form submission.
  FormSubmitted(form);

  for (const auto& autofill_field_ptr : *form_structure) {
    SCOPED_TRACE(autofill_field_ptr->label());
    size_t field_signature_rank =
        autofill_field_ptr->heuristic_type() == ADDRESS_HOME_LINE2 ? 2 : 1;
    std::vector<AutofillField::FieldLogEventType> expected_events =
        ToFieldTypeEvents(*autofill_field_ptr, field_signature_rank);
    expected_events.push_back(ServerPredictionFieldLogEvent{
        .server_type1 = autofill_field_ptr->server_type(),
        .prediction_source1 =
            autofill_field_ptr->server_predictions()[0].source(),
        .server_type2 = std::nullopt,
        .prediction_source2 = FieldPrediction::SOURCE_UNSPECIFIED,
        .server_type_prediction_is_override = false,
        .rank_in_field_signature_group = field_signature_rank,
    });
    // Rationalization.
    bool type_changed =
        autofill_field_ptr->Type().GetAddressType() == ADDRESS_HOME_LINE1 ||
        autofill_field_ptr->Type().GetAddressType() == ADDRESS_HOME_LINE2;
    expected_events.push_back(RationalizationFieldLogEvent{
        .field_type = autofill_field_ptr->Type().GetAddressType(),
        .section_id = 1,
        .type_changed = type_changed,
    });
    EXPECT_THAT(autofill_field_ptr->field_log_events(),
                ArrayEquals(expected_events));
  }
}

// Test that we record field log events correctly for the single field form
// with the IBAN field.
TEST_F(BrowserAutofillManagerWithLogEventsTest, LogIBANField) {
  FormData form = CreateTestIbanFormData();
  FormsSeen({form});

  autofill_manager().FillOrPreviewField(
      mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
      form.global_id(), form.fields().front().global_id(),
      u"CH93 0076 2011 6238 5295 7", FillingProduct::kIban, IBAN_VALUE);
  FormSubmitted(form);

  const std::vector<AutofillField::FieldLogEventType>& fill_field_log_events =
      autofill_manager()
          .FindCachedFormById(form.global_id())
          ->GetFieldById(form.fields()[0].global_id())
          ->field_log_events();
  ASSERT_EQ(CountEventOfType<FillFieldLogEvent>(fill_field_log_events), 1u);
  EXPECT_THAT(
      *FindFirstEventOfType<FillFieldLogEvent>(fill_field_log_events),
      EqualsFillFieldLogEvent(FillFieldLogEvent{
          .fill_event_id = FillEventId(-1),
          .had_value_before_filling = OptionalBoolean::kTrue,
          .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
          .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
          .had_value_after_filling = OptionalBoolean::kTrue,
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kUndefined,
      }));
}

// Tests that no data is saved to Autocomplete when there is an active actor
// task.
TEST_F(BrowserAutofillManagerTest, NoSaveToAutocompleteWhenActorIsActive) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillActorSuppressImport};

  EXPECT_CALL(autofill_client(), IsTabInActorMode).WillOnce(Return(true));
  FormData form = CreateTestAddressFormData();
  EXPECT_CALL(single_field_fill_router(), OnWillSubmitForm).Times(0);
  FormSubmitted(form);
}

// Tests that single field form fillers are not notified about OTR submissions.
TEST_F(BrowserAutofillManagerTest, SingleFieldFormFillerOffTheRecord) {
  autofill_client().set_is_off_the_record(true);
  FormData form = CreateTestAddressFormData();
  EXPECT_CALL(single_field_fill_router(), OnWillSubmitForm).Times(0);
  FormSubmitted(form);
}

// Tests that submitting an uncached form notifies `SingleFieldFillRouter` with
// a null `FormStructure` and skips vote upload.
TEST_F(BrowserAutofillManagerTest,
       OnWillSubmitForm_UncachedFormPassesNullFormStructure) {
  FormData form = CreateTestAddressFormData();
  ASSERT_EQ(autofill_manager().FindCachedFormById(form.global_id()), nullptr);

  EXPECT_CALL(crowdsourcing_manager(), StartUploadRequest).Times(0);
  EXPECT_CALL(single_field_fill_router(),
              OnWillSubmitForm(SameGlobalId(form), testing::IsNull()));
  FormSubmitted(form);
}

// Tests that when a cached form fails `ShouldUploadForm()` (e.g. Autofill is
// disabled while Password Manager still parsed and cached the form),
// `OnWillSubmitForm()` receives an updated clone of the cached `FormStructure`
// preserving field predictions, while import and vote upload are skipped.
TEST_F(BrowserAutofillManagerTest,
       OnWillSubmitForm_CachedFormFailingShouldUploadPreservesPredictions) {
  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);

  FormData form = test::GetFormData(
      {.fields = {{.label = u"Promo Code", .name = u"promo"},
                  {.label = u"OTP", .name = u"otp"},
                  {.label = u"First Name", .name = u"fname"}}});
  FormsSeen({form});

  FormStructure* cached_form =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_NE(cached_form, nullptr);
  test_api(*cached_form)
      .SetFieldTypes(
          /*heuristic_types=*/{UNKNOWN_TYPE, UNKNOWN_TYPE, NAME_FIRST},
          /*server_types=*/{MERCHANT_PROMO_CODE, ONE_TIME_CODE, NAME_FIRST});
  ASSERT_FALSE(autofill_manager().ShouldUploadForm(*cached_form));

  personal_data().test_address_data_manager().ClearProfiles();
  test_api(form).field(0).set_value(u"SAVE20");
  test_api(form).field(1).set_value(u"123456");
  test_api(form).field(2).set_value(u"Elvis");

  EXPECT_CALL(crowdsourcing_manager(), StartUploadRequest).Times(0);
  EXPECT_CALL(single_field_fill_router(),
              OnWillSubmitForm(SameGlobalId(form), testing::NotNull()))
      .WillOnce([&](const FormData& submitted_form,
                    const FormStructure* form_structure) {
        EXPECT_NE(form_structure, cached_form);
        ASSERT_EQ(form_structure->field_count(), 3u);
        EXPECT_THAT(form_structure->field(0)->Type().GetTypes(),
                    Contains(MERCHANT_PROMO_CODE));
        EXPECT_EQ(form_structure->field(0)->value(), u"SAVE20");
        EXPECT_THAT(form_structure->field(1)->Type().GetTypes(),
                    Contains(ONE_TIME_CODE));
        EXPECT_EQ(form_structure->field(1)->value(), u"123456");
        EXPECT_THAT(form_structure->field(2)->Type().GetTypes(),
                    Contains(NAME_FIRST));
        EXPECT_EQ(form_structure->field(2)->value(), u"Elvis");

        single_field_fill_router().SingleFieldFillRouter::OnWillSubmitForm(
            submitted_form, form_structure);
      });

  FormSubmitted(form);
  EXPECT_THAT(personal_data().address_data_manager().GetProfiles(), IsEmpty());
}

// Tests that when fields are dynamically added and removed before submitting a
// cached form that fails `ShouldUploadForm()`, the cloned `FormStructure` is
// updated via `UpdateFormData()` so its field count and fields match the
// submitted `FormData` (satisfying `SingleFieldFillRouter::OnWillSubmitForm`'s
// `CHECK`) while preserving predictions on surviving fields.
TEST_F(BrowserAutofillManagerTest,
       OnWillSubmitForm_CachedFormFailingShouldUploadWithDynamicFieldChanges) {
  FormData form = test::GetFormData(
      {.fields = {{.label = u"Promo Code", .name = u"promo"},
                  {.label = u"Removed OTP", .name = u"otp"},
                  {.label = u"Username", .name = u"username"}}});

  auto form_structure = std::make_unique<FormStructure>(form);
  test_api(*form_structure)
      .SetFieldTypes(
          /*heuristic_types=*/{UNKNOWN_TYPE, UNKNOWN_TYPE, UNKNOWN_TYPE},
          /*server_types=*/{MERCHANT_PROMO_CODE, ONE_TIME_CODE, USERNAME});
  const FormSignature query_signature = form_structure->form_signature();
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);
  const FormStructure* cached_form =
      autofill_manager().FindCachedFormById(form.global_id());
  ASSERT_NE(cached_form, nullptr);
  ASSERT_FALSE(autofill_manager().ShouldUploadForm(*cached_form));

  // Dynamically remove field 1 ("otp") and append two new fields without
  // calling `FormsSeen()`, changing the field count from 3 to 4.
  test_api(form).Remove(1);
  test_api(form).Append(CreateTestFormField("City", "city", "Memphis",
                                            FormControlType::kInputText));
  test_api(form).Append(CreateTestFormField("Notes", "notes", "Hello",
                                            FormControlType::kInputText));
  test_api(form).field(0).set_value(u"SAVE20");
  test_api(form).field(1).set_value(u"elvis");
  ASSERT_EQ(form.fields().size(), 4u);
  ASSERT_EQ(cached_form->field_count(), 3u);

  EXPECT_CALL(crowdsourcing_manager(), StartUploadRequest).Times(0);
  EXPECT_CALL(single_field_fill_router(),
              OnWillSubmitForm(SameGlobalId(form), testing::NotNull()))
      .WillOnce([&](const FormData& submitted_form,
                    const FormStructure* updated_structure) {
        ASSERT_EQ(updated_structure->field_count(), 4u);
        EXPECT_EQ(updated_structure->form_signature(), query_signature);

        EXPECT_THAT(updated_structure->field(0)->Type().GetTypes(),
                    Contains(MERCHANT_PROMO_CODE));
        EXPECT_EQ(updated_structure->field(0)->value(), u"SAVE20");

        EXPECT_THAT(updated_structure->field(1)->Type().GetTypes(),
                    Contains(USERNAME));
        EXPECT_EQ(updated_structure->field(1)->value(), u"elvis");

        EXPECT_THAT(updated_structure->field(2)->Type().GetTypes(),
                    ElementsAre(UNKNOWN_TYPE));
        EXPECT_EQ(updated_structure->field(2)->value(), u"Memphis");

        EXPECT_THAT(updated_structure->field(3)->Type().GetTypes(),
                    ElementsAre(UNKNOWN_TYPE));
        EXPECT_EQ(updated_structure->field(3)->value(), u"Hello");

        // Delegate to the real router to verify its field-count `CHECK` holds.
        single_field_fill_router().SingleFieldFillRouter::OnWillSubmitForm(
            submitted_form, updated_structure);
      });

  FormSubmitted(form);
  EXPECT_EQ(
      autofill_manager().FindCachedFormById(form.global_id())->field_count(),
      3u);
}

// Tests that form import (saving to Autofill) is suppressed when there is an
// active actor task.
TEST_F(BrowserAutofillManagerTest, FormSubmittedActorActive) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillActorSuppressImport};
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);

  EXPECT_CALL(autofill_client(), IsTabInActorMode).WillOnce(Return(true));
  TestAddressDataManager& adm = personal_data().test_address_data_manager();
  adm.ClearProfiles();
  // Auto-accept for import is enabled for this test, so if import were on,
  // the profile would be imported.
  FormSubmitted(response_data);

  EXPECT_THAT(adm.GetProfiles(), IsEmpty());
}

// Test that the value patterns metric is reported.
TEST_F(BrowserAutofillManagerTest, ValuePatternsMetric) {
  struct ValuePatternTestCase {
    const char* value;
    ValuePatternsMetric pattern;
  } kTestCases[] = {
      {"user@okaxis", ValuePatternsMetric::kUpiVpa},
      {"IT60X0542811101000000123456", ValuePatternsMetric::kIban}};
  for (const ValuePatternTestCase test_case : kTestCases) {
    // Set up our form data.
    FormData form = test::GetFormData(
        {.fields = {{.label = u"Some label",
                     .name = u"my-field",
                     .value = base::UTF8ToUTF16(test_case.value)}}});
    FormsSeen({form});

    base::HistogramTester histogram_tester;
    FormSubmitted(form);
    histogram_tester.ExpectUniqueSample("Autofill.SubmittedValuePatterns",
                                        test_case.pattern, 1);
  }
}

// Test that when Autofill is disabled, single field form fill suggestions are
// still queried as a fallback.
TEST_F(BrowserAutofillManagerTest,
       SingleFieldFillSuggestions_SomeWhenAutofillDisabled) {
  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);

  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  MockAutocompleteSuggestions(form.fields()[0].name(), {u"one"});
  OnAskForValuesToFill(form, form.fields()[0]);

  external_delegate()->CheckSuggestions(
      form.fields()[0].global_id(),
      {Suggestion(u"one", SuggestionType::kAutocompleteEntry)});
}

// Test that we do not query for single field form fill suggestions when there
// are Autofill suggestions available.
TEST_F(BrowserAutofillManagerTest,
       SingleFieldFillSuggestions_NoneWhenAutofillPresent) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Ensure that the single field suggestions are not considered for any
  // field.
  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .Times(0);
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions).Times(0);
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .Times(0);

  OnAskForValuesToFill(form, form.fields()[0]);
  // Verify that suggestions are returned.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

// Test that we query for single field form fill suggestions when there are no
// Autofill suggestions available.
TEST_F(BrowserAutofillManagerTest,
       SingleFieldFillSuggestions_SomeWhenAutofillEmpty) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormFieldData& email_field = test_api(form).field(-1);
  ASSERT_EQ(email_field.name(), u"email");
  // No suggestions match "donkey".
  email_field.set_value(u"donkey");
  FormsSeen({form});

  MockAutocompleteSuggestions(email_field.name(), {u"donkey@example.com"});
  OnAskForValuesToFill(form, email_field);

  external_delegate()->CheckSuggestions(
      email_field.global_id(),
      {Suggestion(u"donkey@example.com", SuggestionType::kAutocompleteEntry)});
}

// Test fixture with Autofill for addresses and payment methods disabled.
class BrowserAutofillManagerTest_AutofillDisabled
    : public BrowserAutofillManagerTest {
 public:
  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();
    // Since we are testing a form that submits over HTTP, we also need to set
    // the main frame to HTTP in the client, otherwise mixed form warnings will
    // trigger and autofill will be disabled.
    autofill_client().set_last_committed_primary_main_frame_url(
        GURL("http://example.test"));
    autofill_client().SetAutofillProfileEnabled(false);
    payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);
  }
};

// Test that when Autofill is disabled and the field is a credit card name
// field, single field form fill suggestions are queried.
TEST_F(BrowserAutofillManagerTest_AutofillDisabled,
       SingleFieldFillSuggestions_CreditCardNameFieldShouldAutocomplete) {
  // Set up our form data.
  FormData form = CreateTestCreditCardFormData(/*is_https=*/false,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  // The first field is "Name on card", which should autocomplete.
  FormFieldData& field = test_api(form).field(0);
  field.set_should_autocomplete(true);

  MockAutocompleteSuggestions(field.name(), {u"Elvis"});
  OnAskForValuesToFill(form, field);

  external_delegate()->CheckSuggestions(
      field.global_id(),
      {Suggestion(u"Elvis", SuggestionType::kAutocompleteEntry)});
}

// Test that the situation where there are no Autofill suggestions available,
// and no single field form fill conditions were met is correctly handled. The
// single field form fill conditions were not met because autocomplete is set to
// off and the field is not recognized as a promo code field.
TEST_F(
    BrowserAutofillManagerTest,
    SingleFieldFillSuggestions_NoneWhenAutofillEmptyAndSingleFieldFillConditionsNotMet) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormFieldData& email_field = test_api(form).field(-1);
  ASSERT_EQ(email_field.name(), u"email");
  // No suggestions match "donkey".
  email_field.set_value(u"donkey");
  email_field.set_should_autocomplete(false);
  FormsSeen({form});

  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  OnAskForValuesToFill(form, email_field);

  // Single field form fill was not triggered, so go through the normal autofill
  // flow.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

// Test that the situation where no single field form fill conditions were met
// is handled correctly. The single field form fill conditions were not met
// because autocomplete is set to off and the field is not recognized as a promo
// code field.
TEST_F(BrowserAutofillManagerTest,
       SingleFieldFillSuggestions_NoneWhenSingleFieldFillConditionsNotMet) {
  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);

  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});
  FormFieldData& field = test_api(form).field(0);
  field.set_should_autocomplete(false);

  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  OnAskForValuesToFill(form, field);

  // Single field form fill was not triggered, so go through the normal autofill
  // flow.
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

TEST_F(BrowserAutofillManagerTest, DestructorCancelsSingleFieldFillQueries) {
  EXPECT_CALL(single_field_fill_router(), CancelPendingQueries);
}

// Test that OnLoadedServerPredictions can obtain the FormStructure with the
// signature of the queried form from the API and apply type predictions.
// What we test here:
//  * The API response parser is used.
//  * The query can be processed with a response from the API.
TEST_F(BrowserAutofillManagerTest, OnLoadedServerPredictionsFromApi) {
  // First form on the page.
  FormData form = test::GetFormData({.fields = {{.role = ADDRESS_HOME_CITY},
                                                {.role = ADDRESS_HOME_STATE},
                                                {.role = ADDRESS_HOME_ZIP}}});
  // Simulate having seen this form on page load.
  auto form_structure_instance = std::make_unique<FormStructure>(form);
  FormStructure* form_structure = form_structure_instance.get();
  RegexPredictions regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure->fields());
  form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                               LanguageCode(""), nullptr);
  test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure_instance));

  // Second form on the page.
  FormData form2 = test::GetFormData({.fields = {{.role = NAME_LAST},
                                                 {.role = NAME_MIDDLE},
                                                 {.role = ADDRESS_HOME_ZIP}}});
  auto form_structure_instance2 = std::make_unique<FormStructure>(form2);
  // This pointer is valid as long as autofill manager lives.
  FormStructure* form_structure2 = form_structure_instance2.get();
  regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure2->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure2->fields());
  form_structure2->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                                LanguageCode(""), nullptr);
  test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure_instance2));

  // Make API response with suggestions.
  AutofillQueryResponse response;
  AutofillQueryResponse::FormSuggestion* form_suggestion;
  // Set suggestions for form 1.
  form_suggestion = response.add_form_suggestions();
  test::AddFieldPredictionToForm(form.fields()[0], ADDRESS_HOME_CITY,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[1], ADDRESS_HOME_STATE,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[2], ADDRESS_HOME_ZIP,
                                 form_suggestion);
  // Set suggestions for form 2.
  form_suggestion = response.add_form_suggestions();
  test::AddFieldPredictionToForm(form2.fields()[0], NAME_LAST, form_suggestion);
  test::AddFieldPredictionToForm(form2.fields()[1], NAME_MIDDLE,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form2.fields()[2], ADDRESS_HOME_ZIP,
                                 form_suggestion);

  std::string response_string;
  ASSERT_TRUE(response.SerializeToString(&response_string));
  std::vector<FormSignature> signatures = test::GetEncodedSignatures(
      {raw_ref(*form_structure), raw_ref(*form_structure2)});

  // Run method under test.
  base::HistogramTester histogram_tester;
  test_api(autofill_manager())
      .OnLoadedServerPredictions(base::Base64Encode(response_string),
                                 signatures, {form, form2});

  // We expect the server suggestions to have been applied to the first field of
  // the first form.
  EXPECT_THAT(form_structure->field(0)->Type().GetTypes(),
              ElementsAre(ADDRESS_HOME_CITY));
  EXPECT_THAT(form_structure->field(1)->Type().GetTypes(),
              ElementsAre(ADDRESS_HOME_STATE));
  EXPECT_THAT(form_structure->field(2)->Type().GetTypes(),
              ElementsAre(ADDRESS_HOME_ZIP));
  // We expect the server suggestions to have been applied to the second form as
  // well.
  EXPECT_THAT(form_structure2->field(0)->Type().GetTypes(),
              ElementsAre(NAME_LAST));
  EXPECT_THAT(form_structure2->field(1)->Type().GetTypes(),
              ElementsAre(NAME_MIDDLE));
  EXPECT_THAT(form_structure2->field(2)->Type().GetTypes(),
              ElementsAre(ADDRESS_HOME_ZIP));
}

// Test that when server predictions disagree with the heuristic ones, the
// overall types and sections would be set based on the server one.
TEST_F(BrowserAutofillManagerTest, DetermineHeuristicsWithOverallPrediction) {
  // Set up our form data.
  FormData form =
      test::GetFormData({.fields = {{.role = NAME_FIRST},
                                    {.role = NAME_LAST},
                                    {.role = CREDIT_CARD_NUMBER},
                                    {.role = CREDIT_CARD_EXP_4_DIGIT_YEAR},
                                    {.role = CREDIT_CARD_EXP_MONTH}}});

  // Simulate having seen this form on page load.
  // |form_structure| will be owned by |autofill_manager()|.
  FormStructure* form_structure = [&] {
    auto form_structure = std::make_unique<FormStructure>(form);
    FormStructure* ptr = form_structure.get();
    const RegexPredictions regex_predictions =
        DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                            form_structure->ToFormData(), nullptr);
    regex_predictions.ApplyTo(form_structure->fields());
    form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                                 LanguageCode(""), nullptr);
    test_api(autofill_manager())
        .AddSeenFormStructure(std::move(form_structure));
    return ptr;
  }();

  AutofillQueryResponse response;
  auto* form_suggestion = response.add_form_suggestions();
  test::AddFieldPredictionToForm(form.fields()[0], CREDIT_CARD_NAME_FIRST,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[1], CREDIT_CARD_NAME_LAST,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[2], CREDIT_CARD_NUMBER,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[3], CREDIT_CARD_EXP_MONTH,
                                 form_suggestion);
  test::AddFieldPredictionToForm(form.fields()[4], CREDIT_CARD_EXP_4_DIGIT_YEAR,
                                 form_suggestion);

  std::string response_string;
  ASSERT_TRUE(response.SerializeToString(&response_string));
  base::HistogramTester histogram_tester;
  test_api(autofill_manager())
      .OnLoadedServerPredictions(base::Base64Encode(response_string),
                                 test::GetEncodedSignatures(*form_structure),
                                 {form});

  // Since the card holder name appears as the first name + last name (rather
  // than the full name), and since they appears as the first fields of the
  // section, the heuristics detect them as the address first/last name.
  EXPECT_EQ(NAME_FIRST, form_structure->field(0)->heuristic_type());
  EXPECT_EQ(NAME_LAST, form_structure->field(1)->heuristic_type());
  EXPECT_EQ(CREDIT_CARD_NUMBER, form_structure->field(2)->heuristic_type());
  EXPECT_EQ(CREDIT_CARD_EXP_MONTH, form_structure->field(3)->heuristic_type());
  EXPECT_EQ(CREDIT_CARD_EXP_4_DIGIT_YEAR,
            form_structure->field(4)->heuristic_type());

  // We expect to see the server type as the overall type.
  EXPECT_THAT(form_structure->field(0)->Type().GetTypes(),
              ElementsAre(CREDIT_CARD_NAME_FIRST));
  EXPECT_THAT(form_structure->field(1)->Type().GetTypes(),
              ElementsAre(CREDIT_CARD_NAME_LAST));
  EXPECT_EQ(CREDIT_CARD_NUMBER, form_structure->field(2)->heuristic_type());
  EXPECT_EQ(CREDIT_CARD_EXP_MONTH, form_structure->field(3)->heuristic_type());
  EXPECT_EQ(CREDIT_CARD_EXP_4_DIGIT_YEAR,
            form_structure->field(4)->heuristic_type());

  // Although the heuristic types of the first two fields belongs to the address
  // section, the final fields' section should be based on the overall
  // prediction, therefore they should be grouped in one section.
  const auto section = form_structure->field(0)->section();
  EXPECT_EQ(section, form_structure->field(1)->section());
  EXPECT_EQ(section, form_structure->field(2)->section());
  EXPECT_EQ(section, form_structure->field(3)->section());
  EXPECT_EQ(section, form_structure->field(4)->section());
}

// Test that the form signature for an uploaded form always matches the form
// signature from the query.
TEST_F(BrowserAutofillManagerTest, FormSubmittedWithDifferentFields) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Cache the expected form signature.
  std::string signature = FormStructure(form).FormSignatureAsStr();

  // Change the structure of the form prior to submission.
  // Websites would typically invoke JavaScript either on page load or on form
  // submit to achieve this.
  test_api(form).Remove(-1);
  FormFieldData field = test_api(form).field(3);
  test_api(form).field(3) = form.fields()[7];
  test_api(form).field(7) = std::move(field);

  // Simulate form submission.
  FormSubmitted(form);
  EXPECT_EQ(signature,
            autofill_client().GetVotesUploader().submitted_form_signature());
}

// Test that we do not save form data when submitted fields contain default
// values.
TEST_F(BrowserAutofillManagerTest, FormSubmittedWithDefaultValues) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormFieldData* addr1_field = test_api(form).FindFieldByNameForTest(u"addr1");
  ASSERT_TRUE(addr1_field != nullptr);
  addr1_field->set_value(u"Enter your address");

  FormsSeen({form});

  // Fill the form.
  FormData response_data =
      AutofillFormAndGetResults(form, *addr1_field, kElvisProfileGuid);
  // Set the address field's value back to the default value.
  test_api(response_data).field(3).set_value(u"Enter your address");

  // Simulate form submission. The profile should not be updated with the
  // meaningless default value of the street address field.
  AutofillProfile profile =
      *personal_data().address_data_manager().GetProfileByGUID(
          kElvisProfileGuid);
  profile.ClearFields({ADDRESS_HOME_STREET_ADDRESS});
  personal_data().address_data_manager().UpdateProfile(profile);
  FormSubmitted(response_data);
  EXPECT_FALSE(personal_data()
                   .address_data_manager()
                   .GetProfileByGUID(kElvisProfileGuid)
                   ->HasInfo(ADDRESS_HOME_STREET_ADDRESS));
}

void DoTestFormSubmittedControlWithDefaultValue(
    BrowserAutofillManagerTest* test,
    FormControlType form_control_type) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();

  // Convert the state field to a <select> popup, to make sure that we only
  // reject default values for text fields.
  FormFieldData* state_field = test_api(form).FindFieldByNameForTest(u"state");
  ASSERT_TRUE(state_field != nullptr);
  state_field->set_form_control_type(form_control_type);
  state_field->set_value(base::UTF8ToUTF16(GetElvisAddressFillData().state));
  if (state_field->IsSelectElement()) {
    state_field->set_max_length(0);
  }

  test->FormsSeen({form});

  // Fill the form.
  FormData response_data = test->AutofillFormAndGetResults(
      form, form.fields()[3], kElvisProfileGuid);

  AutofillProfile profile =
      *test->personal_data().address_data_manager().GetProfileByGUID(
          kElvisProfileGuid);
  profile.ClearFields({ADDRESS_HOME_STATE});
  test->personal_data().address_data_manager().UpdateProfile(profile);
  test->FormSubmitted(response_data);
  // Expect that the profile was updated with the value of the state select.
  EXPECT_EQ(state_field->value(), test->personal_data()
                                      .address_data_manager()
                                      .GetProfileByGUID(kElvisProfileGuid)
                                      ->GetRawInfo(ADDRESS_HOME_STATE));
}

// Test that we save form data when a <select> in the form contains the
// default value.
TEST_F(BrowserAutofillManagerTest, FormSubmittedSelectWithDefaultValue) {
  DoTestFormSubmittedControlWithDefaultValue(this, FormControlType::kSelectOne);
}

void DoTestFormSubmittedNonAddressControlWithDefaultValue(
    BrowserAutofillManagerTest* test,
    FormControlType form_control_type) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();

  // Remove phone number field.
  auto phonenumber_it =
      std::ranges::find(form.fields(), u"phonenumber", &FormFieldData::name);
  ASSERT_TRUE(phonenumber_it != form.fields().end());
  test_api(form).fields().erase(phonenumber_it);

  // Insert country code and national phone number fields.
  FormFieldData country_code_field =
      CreateTestFormField("Country Code", "countrycode", "1", form_control_type,
                          "tel-country-code");
  country_code_field.set_origin(form.main_frame_origin());
  test_api(form).Append(std::move(country_code_field));

  FormFieldData phone_number_field =
      CreateTestFormField("Phone Number", "phonenumber", "",
                          FormControlType::kInputText, "tel-national");
  phone_number_field.set_origin(form.main_frame_origin());
  test_api(form).Append(std::move(phone_number_field));

  test->FormsSeen({form});

  // Fill the form.
  FormData response_data = test->AutofillFormAndGetResults(
      form, form.fields()[3], kElvisProfileGuid);

  // Value of country code field should have been saved.
  AutofillProfile profile =
      *test->personal_data().address_data_manager().GetProfileByGUID(
          kElvisProfileGuid);
  profile.ClearFields({PHONE_HOME_WHOLE_NUMBER});
  test->personal_data().address_data_manager().UpdateProfile(profile);
  test->FormSubmitted(response_data);
  std::u16string formatted_phone_number =
      test->personal_data()
          .address_data_manager()
          .GetProfileByGUID(kElvisProfileGuid)
          ->GetRawInfo(PHONE_HOME_WHOLE_NUMBER);
  std::u16string phone_number_numbers_only;
  base::RemoveChars(formatted_phone_number, u"+- ", &phone_number_numbers_only);
  EXPECT_TRUE(phone_number_numbers_only.starts_with(u"1"));
}

// Test that we save form data when a non-country, non-state <select> in the
// form contains the default value.
TEST_F(BrowserAutofillManagerTest,
       FormSubmittedNonAddressSelectWithDefaultValue) {
  DoTestFormSubmittedNonAddressControlWithDefaultValue(
      this, FormControlType::kSelectOne);
}

// Tests that DeterminePossibleFieldTypesForUpload is called when a form is
// submitted.
TEST_F(BrowserAutofillManagerTest,
       DeterminePossibleFieldTypesForUpload_IsTriggered) {
  FormData form = test::GetFormData({.fields = {{.label = u"", .name = u"1"},
                                                {.label = u"", .name = u"2"},
                                                {.label = u"", .name = u"3"}}});
  // Make sure the form is in the cache so that it is processed for Autofill
  // upload.
  FormsSeen({form});

  // These fields should all match.
  std::vector<FieldTypeSet> expected_types = {
      {NAME_FIRST}, {NAME_MIDDLE}, {NAME_MIDDLE_INITIAL}};

  // Once the form is cached, fill the values.
  test_api(form).field(0).set_value(u"Elvis");
  test_api(form).field(1).set_value(u"Aaron");
  test_api(form).field(2).set_value(u"A");

  autofill_client().GetVotesUploader().set_expected_submitted_field_types(
      expected_types);
  FormSubmitted(form);
}

// Test our external delegate is called at the right time.
TEST_F(BrowserAutofillManagerTest, TestExternalDelegate) {
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});
  // Should call the delegate's OnQuery().
  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_TRUE(external_delegate()->on_query_seen());
}

// Test that unfocusing a filled form sends an upload with types matching the
// fields.
TEST_F(BrowserAutofillManagerTest, OnTextFieldValueChangedAndUnfocus_Upload) {
  // Set up our form data (it's already filled out with user data).
  FormData form = test::GetFormData({.fields = {{.role = NAME_FIRST},
                                                {.role = NAME_LAST},
                                                {.role = EMAIL_ADDRESS}}});
  FormsSeen({form});

  std::vector<FieldTypeSet> expected_types = {
      {NAME_FIRST}, {NAME_LAST, NAME_LAST_SECOND}, {EMAIL_ADDRESS}};

  // We will expect these types in the upload and no observed submission (the
  // callback initiated by WaitForAsyncUploadProcess checks these expectations.)
  autofill_client().GetVotesUploader().set_expected_submitted_field_types(
      expected_types);
  autofill_client().GetVotesUploader().set_expected_observed_submission(false);

  // The fields are edited after calling FormsSeen on them. This is because
  // default values are not used for upload comparisons.
  test_api(form).field(0).set_value(u"Elvis");
  test_api(form).field(1).set_value(u"Presley");
  test_api(form).field(2).set_value(u"theking@gmail.com");
  // Simulate editing a field.
  autofill_manager().OnTextFieldValueChanged(
      form, form.fields().front().global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());

  // Simulate lost of focus on the form.
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());
}

// Test that navigating with a filled form sends an upload with types matching
// the fields.
TEST_F(BrowserAutofillManagerTest,
       OnTextFieldValueChangedAndNavigation_Upload) {
  // Set up our form data (it's already filled out with user data).
  FormData form = test::GetFormData({.fields = {{.role = NAME_FIRST},
                                                {.role = NAME_LAST},
                                                {.role = EMAIL_ADDRESS}}});
  FormsSeen({form});

  std::vector<FieldTypeSet> expected_types = {
      {NAME_FIRST}, {NAME_LAST_SECOND, NAME_LAST}, {EMAIL_ADDRESS}};

  // We will expect these types in the upload and no observed submission. (the
  // callback initiated by WaitForAsyncUploadProcess checks these expectations.)
  autofill_client().GetVotesUploader().set_expected_submitted_field_types(
      expected_types);
  autofill_client().GetVotesUploader().set_expected_observed_submission(false);

  // The fields are edited after calling FormsSeen on them. This is because
  // default values are not used for upload comparisons.
  test_api(form).field(0).set_value(u"Elvis");
  test_api(form).field(1).set_value(u"Presley");
  test_api(form).field(2).set_value(u"theking@gmail.com");
  // Simulate editing a field.
  autofill_manager().OnTextFieldValueChanged(
      form, form.fields().front().global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());

  // Simulate a navigation so that the pending form is uploaded.
  autofill_client().GetAutofillDriverFactory().Reset(autofill_driver());
}

// Test that unfocusing a filled form sends an upload with types matching the
// fields.
TEST_F(BrowserAutofillManagerTest, OnDidAutofillFormAndUnfocus_Upload) {
  // Set up our form data (empty).
  FormData form = test::GetFormData({.fields = {{.role = NAME_FIRST},
                                                {.role = NAME_LAST},
                                                {.role = EMAIL_ADDRESS}}});
  FormsSeen({form});

  std::vector<FieldTypeSet> expected_types = {
      {NAME_FIRST}, {NAME_LAST, NAME_LAST_SECOND}, {EMAIL_ADDRESS}};

  // We will expect these types in the upload and no observed submission. (the
  // callback initiated by WaitForAsyncUploadProcess checks these expectations.)
  autofill_client().GetVotesUploader().set_expected_submitted_field_types(
      expected_types);
  autofill_client().GetVotesUploader().set_expected_observed_submission(false);

  // Form was autofilled with user data.
  test_api(form).field(0).set_value(u"Elvis");
  test_api(form).field(1).set_value(u"Presley");
  test_api(form).field(2).set_value(u"theking@gmail.com");
  autofill_manager().OnDidAutofillForm(form,
                                       AutofillManagerTestApi::pass_key());

  // Simulate lost of focus on the form.
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());
}

// Test that suggestions are returned for credit card fields with an
// unrecognized autocomplete attribute.
TEST_F(BrowserAutofillManagerTest,
       GetCreditCardSuggestions_UnrecognizedAttribute) {
  // Set up the form data.
  FormData form = test::GetFormData(
      {.fields = {
           // Set a valid autocomplete attribute on the card name.
           {.role = CREDIT_CARD_NAME_FULL, .autocomplete_attribute = "cc-name"},
           // Set no autocomplete attribute on the card number.
           {.role = CREDIT_CARD_NUMBER},
           {.role = CREDIT_CARD_EXP_MONTH,
            .autocomplete_attribute = "unrecognized"}}});
  FormsSeen({form});

  // Suggestions should be returned for the first two fields
  OnAskForValuesToFill(form, form.fields()[0]);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  OnAskForValuesToFill(form, form.fields()[1]);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  // Suggestions should still be returned for the third field because it is a
  // credit card field.
  OnAskForValuesToFill(form, form.fields()[2]);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

// Regression test for crbug.com/428900385.
TEST_F(BrowserAutofillManagerTest, NullAutofillFieldDoesNotCrash) {
  FormData form = test::GetFormData({.fields = {
                                         {.role = LOYALTY_MEMBERSHIP_ID},
                                     }});

  autofill_manager().FillOrPreviewField(
      mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
      form.global_id(), form.fields().front().global_id(), u"12345678",
      FillingProduct::kLoyaltyCard, LOYALTY_MEMBERSHIP_ID);
}

class BrowserAutofillManagerLoyaltyCardMergeTest
    : public BrowserAutofillManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserAutofillManagerLoyaltyCardMergeTest() {
    feature_list_.InitWithFeatureState(
        features::kAutofillNewSuggestionGeneration, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         BrowserAutofillManagerLoyaltyCardMergeTest,
                         testing::Bool());

// Regression test for crbug.com/600010353: when merging address and loyalty
// card suggestions on a mixed `EMAIL_OR_LOYALTY_MEMBERSHIP_ID` field, only
// domain-affiliated loyalty cards should be shown (inside the "Loyalty cards"
// submenu on Desktop, or appended directly on Android), without an "All your
// loyalty cards" submenu or duplicate top-level manage footers.
TEST_P(BrowserAutofillManagerLoyaltyCardMergeTest,
       EmailSuggestionsMergedWithAffiliatedLoyaltyCardsOnly) {
  const GURL url("https://domain.example");
  autofill_client().set_last_committed_primary_main_frame_url(url);

  LoyaltyCard affiliated_card(
      ValuableId("loyalty_card_id_affiliated"), /*merchant_name=*/"Affiliated",
      /*program_name=*/"Program", /*program_logo=*/GURL("https://empty.url"),
      /*loyalty_card_number=*/"1234", /*merchant_domains=*/{url},
      /*use_date=*/{}, /*use_count=*/0);
  LoyaltyCard non_affiliated_card(
      ValuableId("loyalty_card_id_other"), /*merchant_name=*/"Other",
      /*program_name=*/"Program", /*program_logo=*/GURL("https://empty.url"),
      /*loyalty_card_number=*/"9999",
      /*merchant_domains=*/{GURL("https://other.example")}, /*use_date=*/{},
      /*use_count=*/0);
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards({affiliated_card, non_affiliated_card});

  FormData form =
      test::GetFormData({.fields = {{.role = EMAIL_OR_LOYALTY_MEMBERSHIP_ID,
                                     .origin = url::Origin::Create(url)}},
                         .url = url.spec()});
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields().front());

  const std::vector<Suggestion>& suggestions =
      external_delegate()->suggestions();
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(
      suggestions,
      ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressEntry, u"buddy@gmail.com"),
          EqualsSuggestion(SuggestionType::kAddressEntry, u"theking@gmail.com"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kManageAddress),
          EqualsSuggestion(SuggestionType::kLoyaltyCardEntry, u"1234")));
#else
  EXPECT_THAT(
      suggestions,
      ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressEntry, u"buddy@gmail.com"),
          EqualsSuggestion(SuggestionType::kAddressEntry, u"theking@gmail.com"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kAllLoyaltyCardsEntry,
                           l10n_util::GetStringUTF16(
                               IDS_AUTOFILL_LOYALTY_CARDS_SUBMENU_TITLE)),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kManageAddress)));
  EXPECT_THAT(
      suggestions[3].children,
      ElementsAre(EqualsSuggestion(SuggestionType::kLoyaltyCardEntry, u"1234"),
                  EqualsSuggestion(SuggestionType::kSeparator),
                  EqualsSuggestion(SuggestionType::kManageLoyaltyCard)));
#endif  // BUILDFLAG(IS_ANDROID)
}

// Regression test for crbug.com/600010353: on a non-password email-or-loyalty
// field with only non-affiliated loyalty cards, no loyalty card suggestions or
// submenus should be merged into the email popup.
TEST_P(BrowserAutofillManagerLoyaltyCardMergeTest,
       EmailSuggestionsNotMergedWithNonAffiliatedLoyaltyCards) {
  const GURL url("https://other.example");
  autofill_client().set_last_committed_primary_main_frame_url(url);

  // `CreateLoyaltyCard()` is affiliated with `https://domain.example` only.
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards({test::CreateLoyaltyCard()});

  FormData form =
      test::GetFormData({.fields = {{.role = EMAIL_OR_LOYALTY_MEMBERSHIP_ID,
                                     .origin = url::Origin::Create(url)}},
                         .url = url.spec()});
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields().front());

  EXPECT_THAT(
      external_delegate()->suggestions(),
      ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressEntry, u"buddy@gmail.com"),
          EqualsSuggestion(SuggestionType::kAddressEntry, u"theking@gmail.com"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests that cross-origin loyalty card fields do not merge loyalty cards into
// email suggestions.
TEST_P(BrowserAutofillManagerLoyaltyCardMergeTest,
       EmailSuggestionsNotMergedWithCrossOriginLoyaltyCards) {
  const GURL main_frame_url("https://domain.example");
  autofill_client().set_last_committed_primary_main_frame_url(main_frame_url);

  // `CreateLoyaltyCard()` is affiliated with `https://domain.example`.
  test_api(*autofill_client().GetValuablesDataManager())
      .SetLoyaltyCards({test::CreateLoyaltyCard()});

  FormData form =
      test::GetFormData({.fields = {{.role = EMAIL_OR_LOYALTY_MEMBERSHIP_ID,
                                     .origin = url::Origin::Create(GURL(
                                         "https://cross-origin.example"))}},
                         .url = main_frame_url.spec()});
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields().front());

  EXPECT_THAT(
      external_delegate()->suggestions(),
      ElementsAre(
          EqualsSuggestion(SuggestionType::kAddressEntry, u"buddy@gmail.com"),
          EqualsSuggestion(SuggestionType::kAddressEntry, u"theking@gmail.com"),
          EqualsSuggestion(SuggestionType::kSeparator),
          EqualsSuggestion(SuggestionType::kManageAddress)));
}

TEST_F(BrowserAutofillManagerTest, DontOfferToSavePaymentsCard) {
  FormData form;
  PrepareForRealPanResponse(&form);

  // Manually fill out |form| so we can use it in OnFormSubmitted.
  for (auto& field : test_api(form).fields()) {
    if (field.name() == u"cardnumber") {
      field.set_value(u"4012888888881881");
    } else if (field.name() == u"nameoncard") {
      field.set_value(u"John H Dillinger");
    } else if (field.name() == u"ccmonth") {
      field.set_value(u"01");
    } else if (field.name() == u"ccyear") {
      field.set_value(u"2017");
    }
  }

  CardUnmaskDelegate::UserProvidedUnmaskDetails details;
  details.cvc = u"123";
  full_card_unmask_delegate().OnUnmaskPromptAccepted(details);
  OnDidGetRealPan(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
                  "4012888888881881");
  FormSubmitted(form);
}

TEST_F(BrowserAutofillManagerTest, ProfileDisabledDoesNotSuggest) {
  autofill_client().SetAutofillProfileEnabled(false);

  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields().back());
  // Expect no suggestions as autofill and autocomplete are disabled for
  // addresses.
  external_delegate()->CheckNoSuggestions(form.fields().back().global_id());
}

TEST_F(BrowserAutofillManagerTest, CreditCardDisabledDoesNotSuggest) {
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);

  // Set up our form data.
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  OnAskForValuesToFill(form, form.fields()[0]);
  // Expect no suggestions as autofill and autocomplete are disabled for credit
  // cards.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

TEST_F(BrowserAutofillManagerTest, ShouldUploadForm) {
  // Note: The enforcement of a minimum number of required fields for upload
  // is disabled by default. This tests validates both the disabled and enabled
  // scenarios.
  FormData form;
  form.set_name(u"TestForm");
  form.set_url(GURL("https://example.com/form.html"));
  form.set_action(GURL("https://example.com/submit.html"));

  // Empty Form.
  EXPECT_FALSE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Add a field to the form.
  test_api(form).Append(
      CreateTestFormField("Name", "name", "", FormControlType::kInputText));

  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Add a second field to the form.
  test_api(form).Append(
      CreateTestFormField("Email", "email", "", FormControlType::kInputText));

  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Has less than 3 fields but has autocomplete attribute.
  constexpr char autocomplete[] = "given-name";
  test_api(form).field(0).set_autocomplete_attribute(autocomplete);
  test_api(form).field(0).set_parsed_autocomplete(
      ParseAutocompleteAttribute(autocomplete));

  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Has more than 3 fields, no autocomplete attribute.
  test_api(form).Append(CreateTestFormField("Country", "country", "",
                                            FormControlType::kInputText, ""));
  FormStructure form_structure_3(form);
  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Has more than 3 fields and at least one autocomplete attribute.
  test_api(form).field(0).set_autocomplete_attribute(autocomplete);
  test_api(form).field(0).set_parsed_autocomplete(
      ParseAutocompleteAttribute(autocomplete));
  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Is off the record.
  autofill_client().set_is_off_the_record(true);
  EXPECT_FALSE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Make sure it's reset for the next test case.
  autofill_client().set_is_off_the_record(false);
  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Has one field which is appears to be a password field.
  form.set_fields({CreateTestFormField("Password", "password", "",
                                       FormControlType::kInputPassword)});

  // With min required fields disabled.
  EXPECT_TRUE(autofill_manager().ShouldUploadForm(FormStructure(form)));

  // Autofill disabled.
  autofill_client().SetAutofillProfileEnabled(false);
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);
  EXPECT_FALSE(autofill_manager().ShouldUploadForm(FormStructure(form)));
}

// Verify that no suggestions are shown on desktop for non credit card related
// fields if the initiating field has the "autocomplete" attribute set to off.
TEST_F(BrowserAutofillManagerTest,
       DisplaySuggestions_AutocompleteOffNotRespected_AddressField) {
  // Set up an address form.
  FormData mixed_form = test::GetFormData(
      {.fields = {{.role = NAME_FIRST, .should_autocomplete = false},
                  {.role = NAME_LAST},
                  {.role = ADDRESS_HOME_LINE1}}});
  FormsSeen({mixed_form});

  // Suggestions should be displayed on desktop for this field in all
  // circumstances.
  OnAskForValuesToFill(mixed_form, mixed_form.fields()[0]);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  // Suggestions should always be displayed for all the other fields.
  for (size_t i = 1U; i < mixed_form.fields().size(); ++i) {
    OnAskForValuesToFill(mixed_form, mixed_form.fields()[i]);
    EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  }
}

// Verify that suggestions are shown on desktop for credit card related fields
// even if the initiating field has the "autocomplete" attribute set to off.
TEST_F(BrowserAutofillManagerTest,
       DisplaySuggestions_AutocompleteOff_CreditCardField) {
  // Set up a credit card form.
  FormData mixed_form = test::GetFormData(
      {.fields = {
           {.role = CREDIT_CARD_NAME_FULL, .should_autocomplete = false},
           {.role = CREDIT_CARD_NUMBER},
           {.role = CREDIT_CARD_EXP_MONTH, .should_autocomplete = false}}});
  FormsSeen({mixed_form});

  // Suggestions should always be displayed.
  for (const FormFieldData& mixed_form_field : mixed_form.fields()) {
    ON_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
        .WillByDefault(Return(false));
    ON_CALL(iban_manager(), OnGetSingleFieldSuggestions)
        .WillByDefault(Return(false));
    // Single field form fill suggestions being returned are directly correlated
    // to whether or not the field has autocomplete set to true or false. We
    // know autocomplete must be the single field form filler in this case due
    // to the field not having a type that would route to any of the other
    // single field form fillers.
    ON_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
        .WillByDefault(
            [](const FormData& form, const FormStructure* form_structure,
               const FormFieldData& field, const AutofillField* autofill_field,
               const AutofillClient& client,
               SingleFieldFillRouter::OnSuggestionsReturnedCallback
                   on_suggestions_returned) {
              std::move(on_suggestions_returned).Run(field.global_id(), {});
            });
    OnAskForValuesToFill(mixed_form, mixed_form_field);

    EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  }
}

// Tests that a form with server only types is still autofillable if the form
// gets updated in cache.
TEST_F(BrowserAutofillManagerTest,
       DisplaySuggestionsForUpdatedServerTypedForm) {
  // Create a form with unknown heuristic fields.
  FormData form =
      test::GetFormData({.fields = {{.label = u"Field 1", .name = u"field1"},
                                    {.label = u"Field 2", .name = u"field2"},
                                    {.label = u"Field 3", .name = u"field3"}}});

  auto form_structure = std::make_unique<FormStructure>(form);
  const RegexPredictions regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure->fields());
  form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                               LanguageCode(""), nullptr);
  // Make sure the form can not be autofilled now.
  ASSERT_FALSE(std::ranges::any_of(form_structure->fields(),
                                   &AutofillField::IsFieldFillable));

  for (size_t idx = 0; idx < form_structure->field_count(); ++idx) {
    ASSERT_EQ(UNKNOWN_TYPE, form_structure->field(idx)->heuristic_type());
  }

  // Prepare and set known server fields.
  const std::vector<FieldType> heuristic_types(form.fields().size(),
                                               UNKNOWN_TYPE);
  const std::vector<FieldType> server_types{NAME_FIRST, NAME_MIDDLE, NAME_LAST};
  test_api(*form_structure).SetFieldTypes(heuristic_types, server_types);
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  // Make sure the form can be autofilled.
  for (const FormFieldData& form_field : form.fields()) {
    OnAskForValuesToFill(form, form_field);
    ASSERT_TRUE(external_delegate()->on_suggestions_returned_seen());
  }

  // Modify one of the fields in the original form.
  test_api(form).field(0).set_css_classes(form.fields()[0].css_classes() +
                                          u"a");

  // Expect the form still can be autofilled.
  for (const FormFieldData& form_field : form.fields()) {
    OnAskForValuesToFill(form, form_field);
    EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  }

  // Modify form action URL. This can happen on in-page navigation if the form
  // doesn't have an actual action (attribute is empty).
  form.set_action(net::AppendQueryParameter(form.action(), "arg", "value"));

  // Expect the form still can be autofilled.
  for (const FormFieldData& form_field : form.fields()) {
    OnAskForValuesToFill(form, form_field);
    EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  }
}
TEST_F(BrowserAutofillManagerTest,
       IbanFormProcessed_AutofillOptimizationGuideDeciderPresent) {
  EXPECT_CALL(*autofill_client().GetAutofillOptimizationGuideDecider(),
              OnDidParseForm);
  autofill_manager().AddSeenForm(CreateTestIbanFormData(), {IBAN_VALUE});
}

TEST_F(BrowserAutofillManagerTest,
       IbanFormProcessed_AutofillOptimizationGuideDeciderNotPresent) {
  // Test that form processing doesn't crash when we have an IBAN form but no
  // AutofillOptimizationGuideDecider present.
  autofill_manager().AddSeenForm(CreateTestIbanFormData(), {IBAN_VALUE});
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogAutocomplete_NoHappinessMetricsEmitted) {
  FormData form = test::GetFormData(
      {.fields = {{.label = u"Something", .name = u"something"}}});
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  autofill_manager().DidShowSuggestions(
      {Suggestion(SuggestionType::kAutocompleteEntry)}, /*metadata=*/{},
      form.global_id(), form.fields().back().global_id(), {});
  // No Autofill logs.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(histograms,
              Not(AnyOf(HasSubstr("Autofill.FormEvents.Address"),
                        HasSubstr("Autofill.FormEvents.CreditCard"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogAutofillAddressShownMetric) {
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);

  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // No Autocomplete or credit cards logs.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(histograms,
              Not(AnyOf(HasSubstr("Autocomplete.Events3"),
                        HasSubstr("Autofill.FormEvents.CreditCard"))));
}

// Test that we record field log events correctly for the single field form
// with the IBAN field.
TEST_F(BrowserAutofillManagerTest,
       DidSelectIbanSuggestionAndSubmit_LogIbanFieldMetrics) {
  // Replace the MockSingleFieldFillRouter with the REAL SingleFieldFillRouter.
  autofill_client().set_single_field_fill_router(
      std::make_unique<SingleFieldFillRouter>(
          autofill_client().GetAutocompleteHistoryManager(),
          payments_autofill_client().GetIbanManager(),
          payments_autofill_client().GetMerchantPromoCodeManager()));

  FormData form = CreateTestIbanFormData();
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  // Trigger IBAN suggestion shown.
  DidShowSuggestions(form, /*field_index=*/0, SuggestionType::kIbanEntry);
  Suggestion iban_suggestion(u"TestValue", SuggestionType::kIbanEntry);

  // Verify that the REAL SingleFieldFillRouter successfully routes the
  // selection event, and forward the call to the real IbanManager method.
  EXPECT_CALL(iban_manager(), OnSingleFieldSuggestionSelected(iban_suggestion))
      .WillOnce([&](const Suggestion& suggestion) {
        iban_manager().IbanManager::OnSingleFieldSuggestionSelected(suggestion);
      });
  autofill_manager().OnSingleFieldSuggestionSelected(
      iban_suggestion, form.global_id(), test_api(form).field(0).global_id());

  autofill_manager().FillOrPreviewField(
      mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
      form.global_id(), form.fields().front().global_id(),
      u"CH93 0076 2011 6238 5295 7", FillingProduct::kIban, IBAN_VALUE);

  FormSubmitted(form);

  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Iban",
      autofill_metrics::IbanFormEvent::kLocalIbanFilled, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Iban",
      autofill_metrics::IbanFormEvent::kFormSubmitted, 1);
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogIbanSuggestionsShownMetric) {
  FormData form = CreateTestIbanFormData();
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  autofill_manager().DidShowSuggestions(
      {Suggestion(SuggestionType::kIbanEntry)}, /*metadata=*/{},
      form.global_id(), form.fields().back().global_id(), {});
  autofill_manager().DidShowSuggestions(
      {Suggestion(SuggestionType::kIbanEntry)}, /*metadata=*/{},
      form.global_id(), form.fields().back().global_id(), {});

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Autofill.Iban.Suggestions"),
      BucketsAre(
          base::Bucket(
              autofill_metrics::IbanSuggestionsEvent::kIbanSuggestionsShown, 2),
          base::Bucket(
              autofill_metrics::IbanSuggestionsEvent::kIbanSuggestionsShownOnce,
              1)));
  histogram_tester.ExpectUniqueSample(
      "Autofill.FormEvents.Iban",
      autofill_metrics::IbanFormEvent::kSuggestionShown, 1);
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_CallsMerchantPromoCodeManager) {
  FormData form =
      test::GetFormData({.fields = {{.role = MERCHANT_PROMO_CODE}}});
  FormsSeen({form});

  std::vector<Suggestion> suggestions = {
      Suggestion(SuggestionType::kMerchantPromoCodeEntry)};

  EXPECT_CALL(merchant_promo_code_manager(), DidShowSuggestions);

  autofill_manager().DidShowSuggestions(suggestions, /*metadata=*/{},
                                        form.global_id(),
                                        form.fields().back().global_id(), {});
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_NotifiesPasswordDelegateOfInlineQrCode) {
  FormData form = test::GetFormData(
      {.fields = {{.role = USERNAME, .autocomplete_attribute = "webauthn"}}});
  FormsSeen({form});

  EXPECT_CALL(password_delegate(), OnWebauthnInlineQrCodeSuggestionShown);
  autofill_manager().DidShowSuggestions(
      {Suggestion(SuggestionType::kWebauthnPasskeyQrCode)}, /*metadata=*/{},
      form.global_id(), form.fields().front().global_id(), {});
}

TEST_F(BrowserAutofillManagerTest, Reset_ResetsMerchantPromoCodeManager) {
  EXPECT_CALL(merchant_promo_code_manager(), Reset);
  test_api(autofill_manager()).Reset();
}

TEST_F(BrowserAutofillManagerTest, DidShowSuggestions_LogByType_AddressOnly) {
  // Create a form with name and address fields.
  FormData form = test::GetFormData({.fields = {{.role = NAME_FIRST},
                                                {.role = NAME_LAST},
                                                {.role = ADDRESS_HOME_LINE1}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);

  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusContact"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressOnlyWithoutName) {
  // Create a form with address fields.
  FormData form = test::GetFormData({.fields = {{.role = ADDRESS_HOME_LINE1},
                                                {.role = ADDRESS_HOME_LINE2},
                                                {.role = ADDRESS_HOME_ZIP}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);

  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusContact"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest, DidShowSuggestions_LogByType_ContactOnly) {
  // Create a form with name and contact fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_FIRST},
                  {.role = NAME_LAST},
                  {.role = EMAIL_ADDRESS,
                   .form_control_type = FormControlType::kInputEmail}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.ContactOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.ContactOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusContact"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_ContactOnlyWithoutName) {
  // Create a form with contact fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = PHONE_HOME_COUNTRY_CODE,
                   .autocomplete_attribute = "tel-country-code",
                   .form_control_type = FormControlType::kInputTelephone},
                  {.role = PHONE_HOME_CITY_AND_NUMBER,
                   .autocomplete_attribute = "tel-national",
                   .form_control_type = FormControlType::kInputTelephone},
                  {.role = EMAIL_ADDRESS,
                   .autocomplete_attribute = "email",
                   .form_control_type = FormControlType::kInputEmail}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.ContactOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.ContactOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusContact"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest, DidShowSuggestions_LogByType_PhoneOnly) {
  // Create a form with phone field.
  FormData form = test::GetFormData(
      {.fields = {{.role = PHONE_HOME_COUNTRY_CODE,
                   .autocomplete_attribute = "tel-country-code",
                   .form_control_type = FormControlType::kInputTelephone},
                  {.role = PHONE_HOME_CITY_CODE,
                   .autocomplete_attribute = "tel-area-code",
                   .form_control_type = FormControlType::kInputTelephone},
                  {.role = PHONE_HOME_NUMBER,
                   .autocomplete_attribute = "tel-local",
                   .form_control_type = FormControlType::kInputTelephone}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.PhoneOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.PhoneOnly",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusContact"),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest, DidShowSuggestions_LogByType_Other) {
  // Create a form with name fields.
  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FIRST}, {.role = NAME_MIDDLE}, {.role = NAME_LAST}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.Other",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.Other",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusContact"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressPlusEmail) {
  // Create a form with name, address, and email fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_FIRST},
                  {.role = NAME_LAST},
                  {.role = ADDRESS_HOME_LINE1},
                  {.role = EMAIL_ADDRESS,
                   .form_control_type = FormControlType::kInputEmail}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmail",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmail",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressPlusEmailWithoutName) {
  // Create a form with address and email fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1},
                  {.role = ADDRESS_HOME_LINE2},
                  {.role = EMAIL_ADDRESS,
                   .form_control_type = FormControlType::kInputEmail}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmail",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmail",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressPlusPhone) {
  // Create a form with name fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_FIRST},
                  {.role = NAME_LAST},
                  {.role = ADDRESS_HOME_LINE1},
                  {.role = PHONE_HOME_WHOLE_NUMBER,
                   .form_control_type = FormControlType::kInputTelephone}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressPlusPhoneWithoutName) {
  // Create a form with name, address, and phone fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1},
                  {.role = ADDRESS_HOME_LINE2},
                  {.role = PHONE_HOME_WHOLE_NUMBER,
                   .form_control_type = FormControlType::kInputTelephone}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmailPlusPhone"),
          HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
          HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
          HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
          HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
          HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressPlusEmailPlusPhone) {
  // Create a form with name, address, phone, and email fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_FIRST},
                  {.role = NAME_LAST},
                  {.role = ADDRESS_HOME_LINE1},
                  {.role = PHONE_HOME_WHOLE_NUMBER,
                   .form_control_type = FormControlType::kInputTelephone},
                  {.role = EMAIL_ADDRESS,
                   .form_control_type = FormControlType::kInputEmail}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmailPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmailPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
                HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
                HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
                HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
                HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
                HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogByType_AddressPlusEmailPlusPhoneWithoutName) {
  // Create a form with address, phone, and email fields.
  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1},
                  {.role = PHONE_HOME_WHOLE_NUMBER,
                   .form_control_type = FormControlType::kInputTelephone},
                  {.role = EMAIL_ADDRESS,
                   .form_control_type = FormControlType::kInputEmail}}});
  form.set_button_titles({std::make_pair(
      u"Submit", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE)});
  form.set_submission_event(SubmissionIndicatorEvent::SAME_DOCUMENT_NAVIGATION);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmailPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusEmailPlusPhone",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.Address.AddressPlusContact",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // Logging is not done for other types of address forms.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(
      histograms,
      Not(AnyOf(HasSubstr("Autofill.FormEvents.Address.AddressPlusPhone"),
                HasSubstr("Autofill.FormEvents.Address.AddressPlusEmail "),
                HasSubstr("Autofill.FormEvents.Address.AddressOnly"),
                HasSubstr("Autofill.FormEvents.Address.ContactOnly"),
                HasSubstr("Autofill.FormEvents.Address.PhoneOnly"),
                HasSubstr("Autofill.FormEvents.Address.Other"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_LogAutofillCreditCardShownMetric) {
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  base::HistogramTester histogram_tester;
  DidShowSuggestions(form, /*field_index=*/0, SuggestionType::kCreditCardEntry);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.CreditCard",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.FormEvents.CreditCard",
      autofill_metrics::FORM_EVENT_SUGGESTIONS_SHOWN_ONCE, 1);

  // No Autocomplete or address logs.
  const std::string histograms = histogram_tester.GetAllHistogramsRecorded();
  EXPECT_THAT(histograms, Not(AnyOf(HasSubstr("Autocomplete.Events3"),
                                    HasSubstr("Autofill.FormEvents.Address"))));
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_CreditCard_PreflightFetchingCall) {
  FormData form =
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/false);
  FormsSeen({form});

  EXPECT_CALL(cc_access_manager(), PrepareToFetchCreditCard)
      .Times(IsCreditCardFidoAuthenticationEnabled() ? 1 : 0);
  autofill_manager().DidShowSuggestions(
      {Suggestion(SuggestionType::kCreditCardEntry)}, /*metadata=*/{},
      form.global_id(), form.fields()[0].global_id(), {});
}

TEST_F(BrowserAutofillManagerTest,
       DidShowSuggestions_AddressSuggestion_NoPreflightFetchingCall) {
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  EXPECT_CALL(cc_access_manager(), PrepareToFetchCreditCard).Times(0);
  autofill_manager().DidShowSuggestions(
      {Suggestion(SuggestionType::kAddressEntry)}, /*metadata=*/{},
      form.global_id(), form.fields()[0].global_id(), {});
}

TEST_F(BrowserAutofillManagerTest, PageLanguageGetsCorrectlySet) {
  FormData form = CreateTestAddressFormData();

  autofill_manager().OnFormsSeen({form}, {},
                                 AutofillManagerTestApi::pass_key());
  const FormStructure* parsed_form =
      autofill_manager().FindCachedFormById(form.global_id());

  ASSERT_TRUE(parsed_form);
  EXPECT_EQ(autofill_manager().GetCurrentPageLanguage(), LanguageCode(""));

  autofill_client().GetLanguageState()->SetCurrentLanguage("zh");

  autofill_manager().OnFormsSeen({form}, {},
                                 AutofillManagerTestApi::pass_key());
  parsed_form = autofill_manager().FindCachedFormById(form.global_id());

  EXPECT_EQ(autofill_manager().GetCurrentPageLanguage(), LanguageCode("zh"));
}

// Test language detection on frames depending on whether the frame is the
// outermost active main frame.
class BrowserAutofillManagerTestPageLanguageDetection
    : public BrowserAutofillManagerTest,
      public WithParamInterface<std::tuple<bool, bool, bool>> {
 public:
  BrowserAutofillManagerTestPageLanguageDetection()
      : BrowserAutofillManagerTest({features::kAutofillPageLanguageDetection}) {
  }

  bool is_active() const { return std::get<0>(GetParam()); }
  bool has_parent() const { return std::get<1>(GetParam()); }
  bool is_embedded() const { return std::get<2>(GetParam()); }
};

TEST_P(BrowserAutofillManagerTestPageLanguageDetection, GetsCorrectlyDetected) {
  // Some parameter combinations make the only root frame inactive or embedded,
  // leaving no active primary main frame.
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);

  // The frame under test is the root frame or, if `has_parent()`, a child frame
  // of the root frame.
  autofill_driver(0).SetIsEmbedded(is_embedded());
  if (has_parent()) {
    TestAutofillDriverFactory::CreateParams params = {.parent =
                                                          &autofill_driver(0)};
    if (is_active()) {
      CreateAndActivateAutofillDriver(params);
    } else {
      CreateAutofillDriver(params);
    }
  } else if (!is_active()) {
    DeactivateAutofillDriver(autofill_driver(0));
  }
  const size_t index = has_parent() ? 1 : 0;
  auto& manager = autofill_manager(index);

  MockAutofillManagerObserver observer;
  base::ScopedObservation<AutofillManager, MockAutofillManagerObserver>
      observation{&observer};
  observation.Observe(&manager);

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(observer, OnBeforeFormsSeen);
    EXPECT_CALL(check, Call);
    EXPECT_CALL(observer, OnBeforeFormsSeen)
        .Times(is_active() && !has_parent() && !is_embedded());
  }

  FormData form = CreateTestAddressFormData();
  manager.OnFormsSeen({form}, {}, AutofillManagerTestApi::pass_key());

  check.Call();

  translate::LanguageDetectionDetails language_detection_details;
  language_detection_details.adopted_language = "hu";
  autofill_client().GetLanguageState()->SetCurrentLanguage("hu");

  manager.OnLanguageDetermined(language_detection_details);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserAutofillManagerTestPageLanguageDetection,
                         testing::Combine(testing::Bool(),
                                          testing::Bool(),
                                          testing::Bool()));

// BrowserAutofillManagerTest with different browser profile types.
class BrowserAutofillManagerProfileMetricsTest
    : public BrowserAutofillManagerTest,
      public WithParamInterface<profile_metrics::BrowserProfileType> {
 public:
  profile_metrics::BrowserProfileType profile_type() { return GetParam(); }

  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();
    ON_CALL(autofill_client(), GetProfileType())
        .WillByDefault(Return(profile_type()));
  }
};

// Tests if submitting a form in different browser profile types records correct
// |Autofill.FormSubmission.PerProfileType| metric.
TEST_P(BrowserAutofillManagerProfileMetricsTest,
       FormSubmissionPerProfileTypeMetrics) {
  // Set up our form data.
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});
  OnAskForValuesToFill(form, form.fields()[0]);

  base::HistogramTester histogram_tester;

  FormSubmitted(form);
  histogram_tester.ExpectBucketCount("Autofill.FormSubmission.PerProfileType",
                                     profile_type(), 1);
  histogram_tester.ExpectTotalCount("Autofill.FormSubmission.PerProfileType",
                                    1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    BrowserAutofillManagerProfileMetricsTest,
    ValuesIn({profile_metrics::BrowserProfileType::kRegular,
              profile_metrics::BrowserProfileType::kIncognito,
              profile_metrics::BrowserProfileType::kGuest}));

// Tests that autocomplete-related metrics are emitted correctly on form
// submission.
TEST_F(BrowserAutofillManagerTest, AutocompleteMetrics) {
  // `kAutocompleteValues` corresponds to empty, valid, garbage and off.
  constexpr auto kAutocompleteValues =
      std::to_array<const char*>({"", "name", "asdf", "off"});
  // The 4 possible combinations of heuristic and server type status:
  // - Neither a fillable heuristic type nor a fillable server type.
  // - Only a fillable server type.
  // - Only a fillable heuristic type.
  // - Both a fillable heuristic type and a fillable server type.
  // NO_SERVER_DATA and UNKNOWN_TYPE are both unfillable types, but
  // NO_SERVER_DATA is ignored in the PredictionCollisionType metric.
  constexpr auto kTypeClasses = std::to_array<std::array<FieldType, 2>>(
      {{UNKNOWN_TYPE, NO_SERVER_DATA},
       {UNKNOWN_TYPE, EMAIL_ADDRESS},
       {ADDRESS_HOME_COUNTRY, UNKNOWN_TYPE},
       {ADDRESS_HOME_COUNTRY, EMAIL_ADDRESS}});

  // Create a form with one field per kAutofillValue x kTypeClass combination.
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("https://myform.com/form.html"));
  form.set_action(GURL("https://myform.com/submit.html"));
  std::vector<FieldType> heuristic_types, server_types;
  for (const char* autocomplete : kAutocompleteValues) {
    for (const auto& types : kTypeClasses) {
      test_api(form).Append(CreateTestFormField(
          "", "", "", FormControlType::kInputText, autocomplete));
      heuristic_types.push_back(types[0]);
      server_types.push_back(types[1]);
    }
  }
  // Override the types and simulate seeing the form on page load.
  auto form_structure = std::make_unique<FormStructure>(form);
  const RegexPredictions regex_predictions =
      DetermineRegexTypes(GeoIpCountryCode(""), LanguageCode(""),
                          form_structure->ToFormData(), nullptr);
  regex_predictions.ApplyTo(form_structure->fields());
  form_structure->RationalizeAndAssignSections(GeoIpCountryCode(""),
                                               LanguageCode(""), nullptr);
  test_api(*form_structure).SetFieldTypes(heuristic_types, server_types);
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  // Submit the form and verify that all metrics are collected correctly.
  base::HistogramTester histogram_tester;
  FormSubmitted(form);

  // Expect one entry for each possible PredictionStateAutocompleteStatePair.
  // Fields without type predictions and autocomplete attributes are ignored.
  histogram_tester.ExpectTotalCount(
      "Autofill.Autocomplete.PredictionCollisionState",
      form.fields().size() - 1);
  for (int i = 0; i < 15; ++i) {
    histogram_tester.ExpectBucketCount(
        "Autofill.Autocomplete.PredictionCollisionState", i, 1);
  }

  // A separate PredictionCollisionType metric exists for every prediction-type
  // autocomplete status combination. Above, we created four fields per
  // `kAutocompleteValues` - so we expect 4 samples in every bucket.
  // The exception is the .Server metric, which is not emitted for
  // NO_SERVER_DATA and hence expects only three samples.
  const std::string kTypeHistogram =
      "Autofill.Autocomplete.PredictionCollisionType2.";
  for (const char* suffix : {"Garbage", "None", "Off", "Valid"}) {
    histogram_tester.ExpectTotalCount(kTypeHistogram + "Heuristics." + suffix,
                                      4);
    histogram_tester.ExpectTotalCount(kTypeHistogram + "Server." + suffix, 3);
    histogram_tester.ExpectTotalCount(
        kTypeHistogram + "ServerOrHeuristics." + suffix, 4);
  }
}

// Tests that Autocomplete.KeyMetrics.FillingAcceptance and FillingCorrectness
// are emitted correctly on form submission.
TEST_F(BrowserAutofillManagerTest, AutocompleteKeyMetrics) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillLabelSensitiveAutocomplete};

  FormData form = test::GetFormData({
      .fields = {{.role = NAME_FIRST},
                 {.role = NAME_LAST},
                 {.role = EMAIL_ADDRESS}},
  });
  FormsSeen({form});
  ASSERT_GE(form.fields().size(), 3u);

  auto create_suggestion = [](const std::u16string& value,
                              MatchingType matching_type) {
    Suggestion suggestion(value, SuggestionType::kAutocompleteEntry);
    suggestion.payload = AutocompleteSearchResultLabelSensitive(
        value, matching_type, /*query_name=*/u"name", /*query_label=*/u"label",
        /*count=*/1, /*date_last_used=*/base::Time::Now());
    return suggestion;
  };

  // Field 0: Shown Name and Label suggestions. Select Name ("Alice").
  std::vector<Suggestion> field0_suggestions = {
      create_suggestion(u"Alice", MatchingType::kName),
      create_suggestion(u"Alison", MatchingType::kLabel),
  };
  autofill_manager().DidShowSuggestions(field0_suggestions, /*metadata=*/{},
                                        form.global_id(),
                                        form.fields()[0].global_id(), {});
  autofill_manager().OnSingleFieldSuggestionSelected(
      field0_suggestions[0], form.global_id(), form.fields()[0].global_id());

  // Field 1: Shown Label suggestion. User does not select it.
  std::vector<Suggestion> field1_suggestions = {
      create_suggestion(u"Smith", MatchingType::kLabel),
  };
  autofill_manager().DidShowSuggestions(field1_suggestions, /*metadata=*/{},
                                        form.global_id(),
                                        form.fields()[1].global_id(), {});

  // Field 0 is submitted without edits ("Alice").
  test_api(form).field(0).set_value(u"Alice");
  test_api(form).field(1).set_value(u"Jones");

  base::HistogramTester histogram_tester;
  FormSubmitted(form);

  // Field 0 accepted (true), Field 1 ignored (false) -> total has 1 true, 1
  // false.
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autocomplete.KeyMetrics.FillingAcceptance"),
              BucketsAre(Bucket(false, 1), Bucket(true, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autocomplete.KeyMetrics.FillingAcceptance.ByFieldType"),
      BucketsAre(
          Bucket(
              autofill_metrics::GetBucketForAcceptanceMetricsGroupedByFieldType(
                  NAME_FIRST, /*suggestion_accepted=*/true),
              1),
          Bucket(
              autofill_metrics::GetBucketForAcceptanceMetricsGroupedByFieldType(
                  NAME_LAST, /*suggestion_accepted=*/false),
              1)));

  // Name was shown on Field 0 and accepted -> 1 true.
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingAcceptance.Name", true, 1);

  // Label was shown on Field 0 (not accepted) and Field 1 (not accepted) -> 2
  // false.
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingAcceptance.Label", false, 2);

  // Field 0 was accepted and submitted without edits -> Correctness is true.
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingCorrectness", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingCorrectness.Name", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autocomplete.KeyMetrics.FillingCorrectness.Label", 0);
}

// Tests that Autocomplete.KeyMetrics are emitted even when the submitted form
// was not parsed into a cached FormStructure.
TEST_F(BrowserAutofillManagerTest,
       AutocompleteKeyMetrics_WithoutFormStructure) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillLabelSensitiveAutocomplete};

  // Single-field form where FormsSeen() is not called, so there is no cached
  // FormStructure and ValidateSubmittedForm() returns nullptr.
  FormData form = test::GetFormData({.fields = {{}}});
  Suggestion suggestion(u"Alice", SuggestionType::kAutocompleteEntry);
  suggestion.payload = AutocompleteSearchResultLabelSensitive(
      u"Alice", MatchingType::kName, /*query_name=*/u"name",
      /*query_label=*/u"label", /*count=*/1,
      /*date_last_used=*/base::Time::Now());

  base::HistogramTester histogram_tester;
  autofill_manager().DidShowSuggestions({suggestion}, /*metadata=*/{},
                                        form.global_id(),
                                        form.fields()[0].global_id(), {});
  autofill_manager().OnSingleFieldSuggestionSelected(
      suggestion, form.global_id(), form.fields()[0].global_id());
  test_api(form).field(0).set_value(u"Alice");
  FormSubmitted(form);

  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingAcceptance", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autocomplete.KeyMetrics.FillingAcceptance.ByFieldType", 0);
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingAcceptance.Name", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingCorrectness", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autocomplete.KeyMetrics.FillingCorrectness.Name", true, 1);
}

// Test that we don't treat javascript scheme target URLs as mixed forms.
// Regression test for crbug.com/1135173
TEST_F(BrowserAutofillManagerTest, GetSuggestions_JavascriptUrlTarget) {
  // Set up our form data, using a javascript scheme target URL.
  FormData form =
      test::GetFormData({.fields = {{.role = CREDIT_CARD_NAME_FULL}}});
  form.set_action(GURL("javascript:alert('hello');"));
  OnAskForValuesToFill(form, form.fields()[0]);

  // Check there is no warning.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Test that we don't treat about:blank target URLs as mixed forms.
TEST_F(BrowserAutofillManagerTest, GetSuggestions_AboutBlankTarget) {
  // Set up our form data, using a javascript scheme target URL.
  FormData form =
      test::GetFormData({.fields = {{.role = CREDIT_CARD_NAME_FULL}}});
  form.set_action(GURL("about:blank"));
  OnAskForValuesToFill(form, form.fields()[0]);

  // Check there is no warning.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Tests that both Autofill popup and TTF are hidden on renderer event.
TEST_F(BrowserAutofillManagerTest, HideSuggestionsAndOtherPopups) {
  EXPECT_CALL(autofill_client(),
              HideSuggestions(SuggestionHidingReason::kRendererEvent,
                              Eq(std::nullopt)));
  EXPECT_CALL(autofill_client(), HideAutofillFieldIph);
  EXPECT_CALL(touch_to_fill_delegate(), HideTouchToFill);
  autofill_manager().OnHidePopup(AutofillManagerTestApi::pass_key());
}

// Tests that only Autofill popup is hidden on editing end, but not TTF.
TEST_F(BrowserAutofillManagerTest, OnDidEndTextFieldEditing) {
  EXPECT_CALL(
      autofill_client(),
      HideSuggestions(SuggestionHidingReason::kEndEditing, Eq(std::nullopt)));
  EXPECT_CALL(touch_to_fill_delegate(), HideTouchToFill).Times(0);
  autofill_manager().OnDidEndTextFieldEditing(
      AutofillManagerTestApi::pass_key());
}

// Tests that suggestions are hidden when the focus moves to a non-form field.
// This must not depend on DidEndTextFieldEditing(), which Blink only sends for
// <input> elements (crbug.com/570488818).
TEST_F(BrowserAutofillManagerTest, OnFocusOnNonFormField_HidesSuggestions) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillHideSuggestionsOnFocusChange);
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});
  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_CALL(autofill_client(), HideSuggestions).Times(AnyNumber());
  EXPECT_CALL(
      autofill_client(),
      HideSuggestions(SuggestionHidingReason::kFocusChanged, Eq(std::nullopt)));
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());
}

// Tests that suggestions are hidden when the focus moves to a form field other
// than the one the suggestions were queried for.
TEST_F(BrowserAutofillManagerTest,
       OnFocusOnFormField_HidesSuggestionsOfPreviouslyQueriedField) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillHideSuggestionsOnFocusChange);
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});
  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_CALL(autofill_client(), HideSuggestions).Times(AnyNumber());
  EXPECT_CALL(
      autofill_client(),
      HideSuggestions(SuggestionHidingReason::kFocusChanged, Eq(std::nullopt)));
  autofill_manager().OnFocusOnFormField(form, form.fields()[1].global_id(),
                                        AutofillManagerTestApi::pass_key());
}

// Tests that suggestions are kept when the focus is (re-)announced for the
// very field the suggestions were queried for. Screen readers may defer focus
// events (crbug.com/969202), and the renderer may send AskForValuesToFill()
// before FocusOnFormField() for the same field.
TEST_F(BrowserAutofillManagerTest,
       OnFocusOnFormField_KeepsSuggestionsOfQueriedField) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillHideSuggestionsOnFocusChange);
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});
  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_CALL(autofill_client(), HideSuggestions).Times(AnyNumber());
  EXPECT_CALL(autofill_client(),
              HideSuggestions(SuggestionHidingReason::kFocusChanged, _))
      .Times(0);
  autofill_manager().OnFocusOnFormField(form, form.fields()[0].global_id(),
                                        AutofillManagerTestApi::pass_key());
}

// Tests that keyboard accessory is not shown if TTF is eligible.
TEST_F(BrowserAutofillManagerTest, TouchToFillSuggestionForIban) {
  FormData form = CreateTestIbanFormData();
  FormsSeen({form});

  // A form element click and TTF available, Autofill suggestions not shown.
  EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill)
      .WillOnce(Return(true));
  TryToShowTouchToFill(form, form.fields()[0],
                       /*form_element_was_clicked=*/true);
  EXPECT_FALSE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that Autofill suggestions are not shown if TTF is eligible and shown.
TEST_F(BrowserAutofillManagerTest, AutofillSuggestionsOrTouchToFillForCards) {
  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  const FormFieldData& field = form.fields()[1];

  // Not a form element click, Autofill suggestions shown.
  EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill).Times(0);
  TryToShowTouchToFill(form, field, /*form_element_was_clicked=*/false);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  // TTF not available, Autofill suggestions shown.
  EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill)
      .WillOnce(Return(false));
  TryToShowTouchToFill(form, field, /*form_element_was_clicked=*/true);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  // A form element click and TTF available, Autofill suggestions not shown.
  EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill)
      .WillOnce(Return(true));
  TryToShowTouchToFill(form, field, /*form_element_was_clicked=*/true);
  EXPECT_FALSE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that neither Autofill suggestions nor TTF is triggered if TTF is
// already shown.
TEST_F(BrowserAutofillManagerTest, ShowNothingIfTouchToFillAlreadyShown) {
  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});
  const FormFieldData& field = form.fields()[1];

  EXPECT_CALL(touch_to_fill_delegate(), IsShowingTouchToFill)
      .WillOnce(Return(true));
  EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill).Times(0);
  TryToShowTouchToFill(form, field, /*form_element_was_clicked=*/true);
  EXPECT_FALSE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that OnAfterAskForValuesToFill is notified strictly after
// TryToShowTouchToFill is executed during suggestion generation.
TEST_F(BrowserAutofillManagerTest,
       TouchToFill_OnAfterAskForValuesToFillCalledAfterTryToShowTouchToFill) {
  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});

  MockAutofillManagerObserver observer;
  autofill_manager().AddObserver(&observer);

  bool try_to_show_ttf_called = false;
  bool on_after_called = false;

  base::RunLoop run_loop;
  {
    testing::InSequence s;
    EXPECT_CALL(observer, OnBeforeAskForValuesToFill);
    EXPECT_CALL(touch_to_fill_delegate(), TryToShowTouchToFill).WillOnce([&]() {
      try_to_show_ttf_called = true;
      EXPECT_FALSE(on_after_called);
      return true;
    });
    EXPECT_CALL(observer, OnAfterAskForValuesToFill).WillOnce([&]() {
      on_after_called = true;
      EXPECT_TRUE(try_to_show_ttf_called);
      run_loop.Quit();
    });
  }

  TryToShowTouchToFill(form, form.fields().front(),
                       /*form_element_was_clicked=*/true);
  run_loop.Run();

  EXPECT_TRUE(try_to_show_ttf_called);
  EXPECT_TRUE(on_after_called);

  autofill_manager().RemoveObserver(&observer);
}

// Tests that if an asynchronous suggestion generator query (e.g. Autocomplete)
// is in flight and is cancelled/destroyed on a background ThreadPool sequence,
// `OnAfterAskForValuesToFill` is safely notified on the main thread sequence
// without crashing or violating sequence checker assertions.
TEST_F(BrowserAutofillManagerTest,
       OnAskForValuesToFill_CancelledDatabaseQueryDoesNotCrash) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAutofillNewSuggestionGeneration);

  auto mock_web_data_service =
      base::MakeRefCounted<testing::NiceMock<MockAutofillWebDataService>>();
  MockAutocompleteHistoryManager autocomplete_history_manager(
      mock_web_data_service);
  ON_CALL(autofill_client(), GetAutocompleteHistoryManager)
      .WillByDefault(Return(&autocomplete_history_manager));
  absl::Cleanup reset_autocomplete_manager = [&] {
    ON_CALL(autofill_client(), GetAutocompleteHistoryManager)
        .WillByDefault(Return(nullptr));
  };

  FormData form =
      test::GetFormData({.fields = {{.label = u"label", .name = u"name"}}});
  FormsSeen({form});

  using DbCallback = base::OnceCallback<void(WebDataServiceBase::Handle,
                                             std::unique_ptr<WDTypedResult>)>;

  EXPECT_CALL(*mock_web_data_service, GetFormValuesForElementName)
      .WillOnce([&](const std::u16string&, const std::u16string&, int,
                    DbCallback callback) {
        constexpr int kDbQueryId = 100;
        // Simulate a slow DB query running on a background worker thread:
        // transfer the DB callback to ThreadPool and drop it there without
        // running. This ensures that `callback` is destroyed on the ThreadPool
        // worker thread without running.
        base::ThreadPool::PostTask(
            FROM_HERE,
            base::BindOnce([](DbCallback cb) {}, std::move(callback)));
        return kDbQueryId;
      });

  testing::NiceMock<MockAutofillManagerObserver> observer;
  autofill_manager().AddObserver(&observer);

  base::RunLoop run_loop;
  EXPECT_CALL(observer, OnAfterAskForValuesToFill).WillOnce([&]() {
    run_loop.Quit();
  });

  // Trigger suggestion generation and the DB query.
  OnAskForValuesToFill(form, form.fields().front());

  run_loop.Run();
  autofill_manager().RemoveObserver(&observer);
}

// Tests that compose suggestions are not queried if Autofill has suggestions
// itself.
TEST_F(BrowserAutofillManagerTest, NoComposeSuggestionsByDefault) {
  MockAutofillComposeDelegate compose_delegate;
  ON_CALL(autofill_client(), GetComposeDelegate)
      .WillByDefault(Return(&compose_delegate));

  FormData form = CreateTestAddressFormData();
  test_api(form).field(3).set_form_control_type(FormControlType::kTextArea);
  FormsSeen({form});

  // The third field is meant to correspond to address line 1. For that (unlike
  // for first and last name), parsing also derives that type if it is a
  // textarea.
  EXPECT_CALL(compose_delegate, GetSuggestion).Times(0);
  OnAskForValuesToFill(form, form.fields()[3]);
  external_delegate()->CheckSuggestions(
      form.fields()[3].global_id(),
      {Suggestion(u"123 Apple St., unit 6", u"123 Apple St.", kAddressEntryIcon,
                  SuggestionType::kAddressEntry),
       Suggestion(u"3734 Elvis Presley Blvd., Apt. 10",
                  u"3734 Elvis Presley Blvd.", kAddressEntryIcon,
                  SuggestionType::kAddressEntry),
       Suggestion(SuggestionType::kSeparator),
       CreateManageAddressesSuggestion()});
}

// Tests that Compose suggestions are queried if the trigger source indicates
// that the focus change happened without click/tap interaction. It also
// verifies that neither Autofill nor single form fill suggestions are queried.
TEST_F(BrowserAutofillManagerTest, ComposeSuggestionsOnFocusWithoutClick) {
  MockAutofillComposeDelegate compose_delegate;
  ON_CALL(autofill_client(), GetComposeDelegate)
      .WillByDefault(Return(&compose_delegate));

  FormData form = CreateTestAddressFormData();
  test_api(form).field(3).set_form_control_type(FormControlType::kTextArea);
  FormsSeen({form});

  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .Times(0);
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions).Times(0);
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .Times(0);
  EXPECT_CALL(compose_delegate, ShouldTriggerComposePopup)
      .WillOnce(Return(true));
  EXPECT_CALL(
      compose_delegate,
      GetSuggestion(
          _,
          Property(&FormFieldData::global_id, Eq(form.fields()[3].global_id())),
          AutofillSuggestionTriggerSource::kTextareaFocusedWithoutClick))
      .WillOnce(Return(
          Suggestion(u"Help me write", SuggestionType::kComposeResumeNudge)));
  OnAskForValuesToFill(
      form, form.fields()[3],
      AutofillSuggestionTriggerSource::kTextareaFocusedWithoutClick);
  external_delegate()->CheckSuggestionCount(form.fields()[3].global_id(), 1);
}

// Tests that compose suggestions are queried and shown for textareas if
// Autofill does not have suggestions of its own and the OS is not Android, iOS
// or ChromeOS.
TEST_F(BrowserAutofillManagerTest, ComposeSuggestionsAreQueriedForTextareas) {
  MockAutofillComposeDelegate compose_delegate;
  ON_CALL(autofill_client(), GetComposeDelegate)
      .WillByDefault(Return(&compose_delegate));

  FormData form = test::GetFormData(
      {.fields = {{.form_control_type = FormControlType::kTextArea}}});
  form.set_name(u"MyForm");
  form.set_url(GURL("https://myform.com/form.html"));
  form.set_action(GURL("https://myform.com/submit.html"));
  FormsSeen({form});

  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .Times(0);
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions).Times(0);
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .Times(0);
  EXPECT_CALL(compose_delegate, ShouldTriggerComposePopup)
      .WillOnce(Return(true));
  EXPECT_CALL(
      compose_delegate,
      GetSuggestion(
          _,
          Property(&FormFieldData::global_id, Eq(form.fields()[0].global_id())),
          AutofillSuggestionTriggerSource::kTextFieldValueChanged))
      .WillOnce(Return(
          Suggestion(u"Help me write", SuggestionType::kComposeResumeNudge)));
  OnAskForValuesToFill(form, form.fields()[0]);
  external_delegate()->CheckSuggestionCount(form.fields()[0].global_id(), 1);
}

class BrowserAutofillManagerTest_AutofillAi
    : public BrowserAutofillManagerTest {
 public:
  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();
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

    ai_manager_ = std::make_unique<AutofillAiManager>(&autofill_client());
    ON_CALL(autofill_client(), GetAutofillAiManager)
        .WillByDefault(Return(ai_manager_.get()));
  }
  AutofillAiManager& ai_manager() { return *ai_manager_.get(); }
  AutofillWebDataServiceTestHelper& webdata_helper() { return webdata_helper_; }
  MockAutofillAiPersonalContextAccessManager& pcontext_manager() {
    return pcontext_manager_;
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      {features::kAutofillAiWithDataSchema, features::kAutofillAiOrder}};
  NiceMock<MockAutofillAiPersonalContextAccessManager> pcontext_manager_;
  std::unique_ptr<AutofillAiManager> ai_manager_;
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
};

// Tests that readiness is logged correctly when the readiness information
// doesn't get recorded at pageload but rather later during suggestion
// generation.
TEST_F(BrowserAutofillManagerTest_AutofillAi,
       AutofillAiKeyMetrics_DelayedReadiness) {
  constexpr EntityType kVehicleType = EntityType(EntityTypeName::kVehicle);
  autofill_client().GetEntityDataManager()->AddOrUpdateEntityInstance(
      test::GetVehicleEntityInstance());
  webdata_helper().WaitUntilIdle();

  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FULL, .autocomplete_attribute = "name"},
           {.label = u"Vehicle VIN"},
       }});
  // Simulate loading the form before figuring out the types of the field.
  FormsSeen({form});

  FormStructure* cached_form =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_EQ(cached_form->field(0)->Type().GetAutofillAiType(kVehicleType),
            NAME_FULL);
  ASSERT_EQ(cached_form->field(1)->Type().GetAutofillAiType(kVehicleType),
            UNKNOWN_TYPE);

  // Simulate that a server response set the type of the second field
  // accurately.
  cached_form->field(0)->SetTypeTo(
      AutofillType(VEHICLE_VIN),
      AutofillPredictionSource::kServerCrowdsourcing);

  // This should update the readiness value, taking into consideration that the
  // fields are now better classified.
  OnAskForValuesToFill(form, form.fields()[0]);

  base::HistogramTester histogram_tester;
  FormSubmitted(form);

  histogram_tester.ExpectBucketCount(
      "Autofill.Ai.KeyMetrics.FillingReadiness.Vehicle.Local", 1, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.Ai.KeyMetrics.FillingReadiness.Vehicle", 1, 1);
}

// Tests that opening a domain-fallback sub-popup marks the child
// `kFillAutofillAi` suggestions as shown so `FillingAcceptance` is recorded
// alongside `FillingAssistance` when a fallback suggestion is accepted.
TEST_F(BrowserAutofillManagerTest_AutofillAi,
       AutofillAiKeyMetrics_FallbackSubPopupOpenedAndAccepted) {
  const EntityInstance order = test::GetOrderEntityInstance({
      .id = u"ORD-123",
      .merchant_domain = u"merchant.example",
  });
  autofill_client().GetEntityDataManager()->OnPrefetchContextComplete(
      pcontext_manager(), std::vector<EntityInstance>{order});
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("https://other-site.example"));

  FormData form = test::GetFormData(
      {.fields = {{.role = ORDER_ID}}, .url = "https://other-site.example"});
  FormsSeen({form});
  FormStructure* cached_form =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(cached_form);
  cached_form->field(0)->SetTypeTo(
      AutofillType(ORDER_ID), AutofillPredictionSource::kServerCrowdsourcing);
  ai_manager().UpdateLoggerReadinessData(*cached_form);

  std::vector<Suggestion> root_suggestions =
      ai_manager().GetSuggestions(*cached_form, form.fields()[0]);
  ASSERT_FALSE(root_suggestions.empty());
  ASSERT_EQ(root_suggestions[0].type, SuggestionType::kAutofillAiOtherOrders);
  ASSERT_FALSE(root_suggestions[0].children.empty());

  // 1. Show the root popup containing `kAutofillAiOtherOrders`.
  autofill_manager().DidShowSuggestions(root_suggestions, /*metadata=*/{},
                                        form.global_id(),
                                        form.fields()[0].global_id(), {});
  // 2. Open the fallback sub-popup containing the child `kFillAutofillAi`
  // suggestion.
  autofill_manager().DidShowSuggestions(root_suggestions[0].children,
                                        {.multi_index = {0}}, form.global_id(),
                                        form.fields()[0].global_id(), {});
  // 3. Accept the fallback order suggestion and submit the form.
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields()[0].global_id(), FillingProduct::kAutofillAi, &order,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
      /*blocked_fields=*/{});
  test_api(autofill_manager()).RunPendingPostFillTasks();

  base::HistogramTester histogram_tester;
  FormSubmitted(form);

  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingAssistance.Order.PersonalContext", true,
      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.KeyMetrics.FillingAcceptance.Order.PersonalContext", true,
      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Funnel.Submitted.SuggestionAfterReadiness.Order."
      "PersonalContext",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.Funnel.Submitted.FillAfterSuggestion.Order.PersonalContext",
      true, 1);
}

class BrowserAutofillManagerTest_MockAutofillAi
    : public BrowserAutofillManagerTest {
 public:
  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();
    autofill_client().set_entity_data_manager(
        std::make_unique<EntityDataManager>(
            autofill_client().GetPrefs(),
            autofill_client().GetIdentityManager(),
            autofill_client().GetSyncService(),
            webdata_helper_.autofill_webdata_service(),
            /*history_service=*/nullptr,
            /*pcontext_manager=*/nullptr,
            /*strike_database=*/nullptr,
            /*variation_country_code=*/GeoIpCountryCode("US")));
    autofill_client().GetEntityDataManager()->AddOrUpdateEntityInstance(
        test::GetPassportEntityInstance());
    autofill_client().GetEntityDataManager()->AddOrUpdateEntityInstance(
        test::GetDriversLicenseEntityInstance());
    webdata_helper_.WaitUntilIdle();
    autofill_client().SetUpPrefsAndIdentityForAutofillAi();

    mock_ai_manager_ =
        std::make_unique<NiceMock<MockAutofillAiManager>>(&autofill_client());
    ON_CALL(autofill_client(), GetAutofillAiManager)
        .WillByDefault(Return(mock_ai_manager_.get()));
    test_api(*autofill_client().GetFormDataImporter())
        .set_autofill_ai_form_data_importer(
            std::make_unique<NiceMock<MockAutofillAiFormDataImporter>>(
                &autofill_client()));

    GenerateNewPassportForm(/*autocomplete_unrecognized=*/false);
  }

  const FormData& passport_form() const { return passport_form_; }

  FormGlobalId SeeForm(bool may_run_model,
                       bool add_autofill_ai_predictions = true) {
    LOG_IF(ERROR, may_run_model && !base::FeatureList::IsEnabled(
                                       features::kAutofillAiServerModel))
        << __func__ << "(/*may_run_model=*/true, ...)"
        << " cannot run the model because AutofillAiServerModel is disabled";

    FormData form = passport_form();
    FormStructure* form_structure = nullptr;
    {
      auto fs = std::make_unique<FormStructure>(form);
      form_structure = fs.get();
      const RegexPredictions regex_predictions = DetermineRegexTypes(
          GeoIpCountryCode(""), LanguageCode(""), fs->ToFormData(), nullptr);
      regex_predictions.ApplyTo(fs->fields());
      fs->RationalizeAndAssignSections(GeoIpCountryCode(""), LanguageCode(""),
                                       nullptr);
      test_api(autofill_manager()).AddSeenFormStructure(std::move(fs));
    }

    // Make API response with suggestions.
    std::string server_response;
    {
      AutofillQueryResponse response;
      AutofillQueryResponse::FormSuggestion* form_suggestion =
          response.add_form_suggestions();

      auto add_predictions = [&](const FormFieldData& field,
                                 std::vector<FieldPrediction> predictions) {
        if (!add_autofill_ai_predictions) {
          std::erase_if(predictions, [](const auto& prediction) {
            return prediction.source() == FieldPrediction::SOURCE_AUTOFILL_AI;
          });
        }
        AddFieldPredictionsToForm(field, predictions, form_suggestion);
      };

      add_predictions(
          form.fields()[0],
          {CreateFieldPrediction(NAME_FIRST,
                                 FieldPrediction::SOURCE_AUTOFILL_DEFAULT)});
      add_predictions(
          form.fields()[1],
          {CreateFieldPrediction(NAME_LAST,
                                 FieldPrediction::SOURCE_AUTOFILL_DEFAULT)});
      add_predictions(
          form.fields()[2],
          {CreateFieldPrediction(PASSPORT_NUMBER,
                                 FieldPrediction::SOURCE_AUTOFILL_AI)});
      form_suggestion->set_run_autofill_ai_model(may_run_model);
      response.SerializeToString(&server_response);
    }

    test_api(autofill_manager())
        .OnLoadedServerPredictions(base::Base64Encode(server_response),
                                   test::GetEncodedSignatures(*form_structure),
                                   {form});
    return form.global_id();
  }

  void GenerateNewPassportForm(bool autocomplete_unrecognized) {
    passport_form_ = test::GetFormData(
        {.fields = {{.name = u"First name",
                     .autocomplete_attribute =
                         autocomplete_unrecognized ? "nonsense" : ""},
                    {.name = u"Last name"},
                    {.name = u"Passport number"},
                    {.name = u"Passport issue date"}}});
  }

  MockAutofillAiManager& mock_ai_manager() { return *mock_ai_manager_.get(); }
  MockAutofillAiFormDataImporter& mock_ai_importer() {
    return *static_cast<MockAutofillAiFormDataImporter*>(
        &autofill_client()
             .GetFormDataImporter()
             ->GetAutofillAiFormDataImporter());
  }
  AutofillWebDataServiceTestHelper& webdata_helper() { return webdata_helper_; }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kAutofillAiWithDataSchema};
  std::unique_ptr<NiceMock<MockAutofillAiManager>> mock_ai_manager_;
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  FormData passport_form_;
};

// Tests that Autofill AI suggestions are shown.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi, ShowAutofillAiSuggestions) {
  SeeForm(/*may_run_model=*/false);

  OnAskForValuesToFill(
      passport_form(), passport_form().fields().front(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  EXPECT_THAT(
      external_delegate()->suggestions(),
      ElementsAre(
          EqualsSuggestion(SuggestionType::kFillAutofillAi, u"Pippi"),
          EqualsSuggestion(SuggestionType::kSeparator),
          AnyOf(EqualsSuggestion(SuggestionType::kManageAutofillAiIdentityDocs),
                EqualsSuggestion(SuggestionType::kManageAutofillAi))));
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Tests that no Autofill AI suggestions are shown if the autocomplete attribute
// is unrecognized.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       NoAutofillAiSuggestionsForAutocompleteUnrecognized) {
  GenerateNewPassportForm(/*autocomplete_unrecognized=*/true);
  SeeForm(/*may_run_model=*/false);

  OnAskForValuesToFill(
      passport_form(), passport_form().fields().front(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  external_delegate()->CheckNoSuggestions(
      passport_form().fields().front().global_id());
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Tests that if a name field is dynamically assigned to an Autofill AI entity
// that cannot fill that specific field, Autofill falls back to showing matching
// address suggestions on that field.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       ShowNoSuggestionsIfCollision) {
  autofill_client().GetEntityDataManager()->AddOrUpdateEntityInstance(
      test::GetPassportEntityInstance({.name = nullptr}));
  webdata_helper().WaitUntilIdle();
  SeeForm(/*may_run_model=*/false);

  OnAskForValuesToFill(
      passport_form(), passport_form().fields().front(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  EXPECT_THAT(external_delegate()->suggestions(),
              Contains(EqualsSuggestion(SuggestionType::kAddressEntry)));
}

// Tests that on an insecure context, Autofill AI suggestions are suppressed
// while shared fields still fall back to regular Address suggestions.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       NoAutofillAiSuggestionsOnInsecureContext_FallsBackToAddress) {
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("http://insecure.test"));
  ASSERT_FALSE(autofill_client().IsContextSecure());
  SeeForm(/*may_run_model=*/false);

  // Autofill AI-only field produces no suggestions.
  OnAskForValuesToFill(
      passport_form(), passport_form().fields()[2],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  external_delegate()->CheckNoSuggestions(
      passport_form().fields()[2].global_id());

  // Shared name field falls back to Address Autofill.
  OnAskForValuesToFill(
      passport_form(), passport_form().fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  EXPECT_THAT(
      external_delegate()->suggestions(),
      AllOf(Contains(EqualsSuggestion(SuggestionType::kAddressEntry)),
            Not(Contains(EqualsSuggestion(SuggestionType::kFillAutofillAi)))));
}

class BrowserAutofillManagerTest_MockAutofillAi_ImportPriority
    : public BrowserAutofillManagerTest_MockAutofillAi,
      public testing::WithParamInterface<bool> {
 public:
  BrowserAutofillManagerTest_MockAutofillAi_ImportPriority() {
    feature_list_.InitWithFeatureState(
        features::kAutofillPrioritizePaymentsSaveOverAutofillAi,
        prioritize_payments_over_autofill_ai());
  }

  bool prioritize_payments_over_autofill_ai() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    BrowserAutofillManagerTest_MockAutofillAi_ImportPriority,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "PrioritizePayments" : "Default";
    });

// Tests that an Autofill profile is not imported into the address data manager
// when the submitted form was imported by AutofillAI.
TEST_P(BrowserAutofillManagerTest_MockAutofillAi_ImportPriority,
       ProfileNotImportedOnSuccessfulAutofillAiImport) {
  TestAddressDataManager& adm = personal_data().test_address_data_manager();
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Fill the form.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);
  AutofillProfile filled_profile = *adm.GetProfileByGUID(kElvisProfileGuid);

  // Remove the filled profile and simulate form submission. Since the
  // `personal_data()`'s auto accept imports for testing is enabled, expect
  // that the profile should be imported again which it's not because of
  // prediction improvements.
  adm.ClearProfiles();
  ASSERT_TRUE(adm.GetProfiles().empty());
  EXPECT_CALL(mock_ai_manager(), OnFormSubmitted(_, _));
  EXPECT_CALL(mock_ai_importer(), MaybeImportForm(_, _, /*allow_prompt=*/true))
      .WillOnce(Return(true));
  EXPECT_CALL(mock_ai_manager(), MaybeShowWalletReminderNotice).Times(0);
  FormSubmitted(response_data);
  EXPECT_TRUE(adm.GetProfiles().empty());
}

// Tests that an Autofill profile is imported into the address data manager when
// the submitted form was not imported by AutofillAI.
TEST_P(BrowserAutofillManagerTest_MockAutofillAi_ImportPriority,
       ProfileImportedOnFailedAutofillAiImport) {
  TestAddressDataManager& adm = personal_data().test_address_data_manager();
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  // Fill the form.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);
  AutofillProfile filled_profile = *adm.GetProfileByGUID(kElvisProfileGuid);

  // Remove the filled profile and simulate form submission. Since the
  // `personal_data()`'s auto accept imports for testing is enabled, expect
  // that the profile is imported again.
  adm.ClearProfiles();
  ASSERT_TRUE(adm.GetProfiles().empty());
  EXPECT_CALL(mock_ai_manager(), OnFormSubmitted(_, _));
  EXPECT_CALL(mock_ai_importer(), MaybeImportForm(_, _, /*allow_prompt=*/true))
      .WillOnce(Return(false));
  if (prioritize_payments_over_autofill_ai()) {
    // With the flag on, the address prompt suppresses Autofill AI's Wallet
    // reminder notice.
    EXPECT_CALL(mock_ai_manager(), MaybeShowWalletReminderNotice).Times(0);
  } else {
    // With the flag off, Autofill AI's Wallet reminder notice is checked before
    // `FormDataImporter` runs.
    EXPECT_CALL(mock_ai_manager(), MaybeShowWalletReminderNotice)
        .WillOnce(Return(false));
  }
  FormSubmitted(response_data);
  EXPECT_FALSE(adm.GetProfiles().empty());
}

// Tests that when `kAutofillPrioritizePaymentsSaveOverAutofillAi` is enabled
// and no save/update prompt or Payments Wallet reminder notice applies,
// `AutofillAiManager::MaybeShowWalletReminderNotice()` is invoked.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       NoSavePrompts_ShowsAutofillAiWalletReminderNotice) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillPrioritizePaymentsSaveOverAutofillAi};
  FormsSeen({passport_form()});

  EXPECT_CALL(mock_ai_manager(), OnFormSubmitted(_, _));
  EXPECT_CALL(mock_ai_importer(), MaybeImportForm(_, _, /*allow_prompt=*/true))
      .WillOnce(Return(false));
  EXPECT_CALL(mock_ai_manager(), MaybeShowWalletReminderNotice)
      .WillOnce(Return(true));
  FormSubmitted(passport_form());
}

// Tests that an Autofill profile is not imported when `MaybeImportForm()`
// returns false but `MaybeShowWalletReminderNotice()` shows a Wallet reminder
// notice.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       ProfileNotImportedWhenAutofillAiShowsWalletReminderNotice) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillPrioritizePaymentsSaveOverAutofillAi);
  TestAddressDataManager& adm = personal_data().test_address_data_manager();
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);
  ExpectFilledAddressFormElvis(response_data, false);

  adm.ClearProfiles();
  ASSERT_TRUE(adm.GetProfiles().empty());
  EXPECT_CALL(mock_ai_manager(), OnFormSubmitted(_, _));
  EXPECT_CALL(mock_ai_importer(), MaybeImportForm(_, _, /*allow_prompt=*/true))
      .WillOnce(Return(false));
  EXPECT_CALL(mock_ai_manager(), MaybeShowWalletReminderNotice)
      .WillOnce(Return(true));
  FormSubmitted(response_data);
  EXPECT_TRUE(adm.GetProfiles().empty());
}

// Tests that Autofill suggestions are not shown if TouchToFillAutofill is
// eligible. The private inference notice should not be shown
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       TouchToFillAutofillSuggestion_ShowsIfEligible) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiUsePrivateAi};
  autofill_client().GetPrefs()->ClearPref(
      prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp);
  SeeForm(/*may_run_model=*/false);

  // The private inference notice should not be shown when touch to fill bottom
  // sheet is shown.
  EXPECT_CALL(autofill_client(), ShowAutofillAiPrivateInferenceNotice).Times(0);

  EXPECT_CALL(touch_to_fill_autofill_delegate(), TryToShowTouchToFill)
      .WillOnce(testing::Return(true));
  TryToShowTouchToFill(passport_form(), passport_form().fields().front(),
                       /*form_element_was_clicked=*/true);
  EXPECT_THAT(external_delegate()->suggestions(), IsEmpty());
  EXPECT_FALSE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that Autofill suggestions are shown if TouchToFillAutofill is not
// eligible.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       PrivateInferenceNotice_DoesNotShowIfAutofillUiCantBeShown) {
  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(IS_ANDROID)
  // Disable the bottom sheet, so that the message is suppressed by
  // `CanShowAutofillUi()` and not by the bottom sheet feature.
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiUsePrivateAi},
      /*disabled_features=*/{
          features::kAutofillAiPrivateInferenceNoticeBottomSheet});
#else
  feature_list.InitAndEnableFeature(features::kAutofillAiUsePrivateAi);
#endif  // BUILDFLAG(IS_ANDROID)
  autofill_client().GetPrefs()->ClearPref(
      prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp);
  EXPECT_CALL(autofill_driver(), CanShowAutofillUi)
      .WillRepeatedly(Return(false));
  SeeForm(/*may_run_model=*/false);

  EXPECT_CALL(touch_to_fill_autofill_delegate(), TryToShowTouchToFill)
      .WillOnce(testing::Return(false));
  // The private inference notice should not be shown when Autofill UI cannot be
  // shown.
  EXPECT_CALL(autofill_client(), ShowAutofillAiPrivateInferenceNotice).Times(0);
  TryToShowTouchToFill(passport_form(), passport_form().fields().front(),
                       /*form_element_was_clicked=*/true);
  EXPECT_THAT(external_delegate()->suggestions(),
              Contains(EqualsSuggestion(
                  SuggestionType::kAutofillAiPrivateInferenceNotice)));
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

// Tests that Autofill suggestions are shown if TouchToFillAutofill is not
// eligible.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       TouchToFillAutofillSuggestion_DoesNotShowIfNotEligible) {
  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(IS_ANDROID)
  // The Android message is only shown if the bottom sheet is disabled.
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiUsePrivateAi},
      /*disabled_features=*/{
          features::kAutofillAiPrivateInferenceNoticeBottomSheet});
#else
  feature_list.InitAndEnableFeature(features::kAutofillAiUsePrivateAi);
#endif  // BUILDFLAG(IS_ANDROID)
  autofill_client().GetPrefs()->ClearPref(
      prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp);
  SeeForm(/*may_run_model=*/false);

  EXPECT_CALL(touch_to_fill_autofill_delegate(), TryToShowTouchToFill)
      .WillOnce(testing::Return(false));
  // The private inference notice should be shown when touch to fill bottom
  // sheet is not shown.
  EXPECT_CALL(autofill_client(), ShowAutofillAiPrivateInferenceNotice);
  TryToShowTouchToFill(passport_form(), passport_form().fields().front(),
                       /*form_element_was_clicked=*/true);
  EXPECT_THAT(external_delegate()->suggestions(),
              Contains(EqualsSuggestion(
                  SuggestionType::kAutofillAiPrivateInferenceNotice)));
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}

#if BUILDFLAG(IS_ANDROID)
// Tests that the private inference notice is never shown as an Android message
// if the bottom sheet feature is enabled, even if Touch To Fill isn't shown.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       PrivateInferenceNotice_DoesNotShowMessageIfBottomSheetFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillAiUsePrivateAi,
       features::kAutofillAiPrivateInferenceNoticeBottomSheet},
      /*disabled_features=*/{});
  autofill_client().GetPrefs()->ClearPref(
      prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp);
  SeeForm(/*may_run_model=*/false);

  EXPECT_CALL(touch_to_fill_autofill_delegate(), TryToShowTouchToFill)
      .WillOnce(testing::Return(false));
  EXPECT_CALL(autofill_client(), ShowAutofillAiPrivateInferenceNotice).Times(0);
  TryToShowTouchToFill(passport_form(), passport_form().fields().front(),
                       /*form_element_was_clicked=*/true);
  EXPECT_THAT(external_delegate()->suggestions(),
              Contains(EqualsSuggestion(
                  SuggestionType::kAutofillAiPrivateInferenceNotice)));
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
class BrowserAutofillManagerTest_MockAutofillAi_WithModel
    : public BrowserAutofillManagerTest_MockAutofillAi {
 public:
  void SetUp() override {
    BrowserAutofillManagerTest_MockAutofillAi::SetUp();
    ON_CALL(autofill_client(), GetAutofillAiModelCache)
        .WillByDefault(Return(&cache_));
    ON_CALL(autofill_client(), GetAutofillAiModelExecutor)
        .WillByDefault(Return(&executor_));
  }

  MockAutofillAiModelCache& cache() { return cache_; }
  MockAutofillAiModelExecutor& executor() { return executor_; }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAutofillAiServerModel};
  NiceMock<MockAutofillAiModelCache> cache_;
  NiceMock<MockAutofillAiModelExecutor> executor_;
};

// Tests that the Autofill AI server model is run if cache and model are
// available and the form is not contained in the cache.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi_WithModel,
       AutofillAiServerModelRun) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiServerModel,
      {{"autofill_ai_model_send_apc", "false"}});

  ON_CALL(cache(), Contains).WillByDefault(Return(false));
  EXPECT_CALL(autofill_client(), GetAiPageContent).Times(0);
  EXPECT_CALL(executor(), GetPredictions);
  SeeForm(/*may_run_model=*/true);
}

// Tests that BAM requests annotated page content and passes it on to the
// model executor if kAutofillAiServerModelSendPageContent is true.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi_WithModel,
       AutofillAiServerModelReceivesAnnotatedPageContent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiServerModel,
      {{"autofill_ai_model_send_apc", "true"}});

  ON_CALL(cache(), Contains).WillByDefault(Return(false));
  EXPECT_CALL(autofill_client(), GetAiPageContent)
      .WillOnce(RunOnceCallback<0>(
          optimization_guide::proto::AnnotatedPageContent()));
  EXPECT_CALL(executor(), GetPredictions(_, _, Not(Eq(std::nullopt))));
  SeeForm(/*may_run_model=*/true);
}

// Tests that the Autofill AI server model is not run if the form is already
// contained in the cache.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi_WithModel,
       AutofillAiServerModelNotRunWhenInCache) {
  ON_CALL(cache(), Contains).WillByDefault(Return(true));
  EXPECT_CALL(executor(), GetPredictions).Times(0);
  SeeForm(/*may_run_model=*/true);
}

// Tests that the Autofill AI server model is not run if the form is not
// eligible.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi_WithModel,
       AutofillAiServerModelNotRunWhenNotFormIneligible) {
  ON_CALL(cache(), Contains).WillByDefault(Return(false));
  EXPECT_CALL(executor(), GetPredictions).Times(0);
  SeeForm(/*may_run_model=*/false);
}

// Tests that the Autofill AI server model is not run if the user does not have
// model permissions.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi_WithModel,
       AutofillAiServerModelNotRunWhenNotUserIneligible) {
  autofill_client().SetCanUseModelExecutionFeatures(false);
  ON_CALL(cache(), Contains).WillByDefault(Return(false));
  EXPECT_CALL(executor(), GetPredictions).Times(0);
  SeeForm(/*may_run_model=*/true);
}

// Tests that cache results are used to populate field server types.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi_WithModel, CacheResultUsed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiServerModel,
      {{"autofill_ai_model_use_cache_results", "true"}});

  // Get the same form that will be seen to calculate the field signatures.
  const FormData form = passport_form();
  const FieldSignature field_signature1 =
      CalculateFieldSignatureForField(form.fields()[2]);
  const FieldSignature field_signature2 =
      CalculateFieldSignatureForField(form.fields()[3]);
  const FormSignature form_signature = CalculateFormSignature(form);

  using FieldIdentifier = AutofillAiModelCache::FieldIdentifier;
  using ModelFieldPrediction = AutofillAiModelCache::FieldPrediction;
  auto predictions = base::flat_map<FieldIdentifier, ModelFieldPrediction>(
      {std::pair{
           FieldIdentifier{.signature = field_signature1},
           ModelFieldPrediction({PASSPORT_NUMBER, NATIONAL_ID_CARD_NUMBER})},
       std::pair{
           FieldIdentifier{.signature = field_signature2},
           ModelFieldPrediction(
               {PASSPORT_ISSUE_DATE},
               AutofillFormatString(u"D.M.YYYY", FormatString_Type_DATE))}});

  EXPECT_CALL(cache(), Contains(form_signature)).WillOnce(Return(true));
  EXPECT_CALL(cache(), GetFieldPredictions(form_signature))
      .WillOnce(Return(predictions));
  EXPECT_CALL(executor(), GetPredictions).Times(0);
  const FormGlobalId form_id =
      SeeForm(/*may_run_model=*/true, /*add_autofill_ai_predictions=*/false);

  // Check that we set predictions on the form.
  const FormStructure* const fs =
      autofill_manager().FindCachedFormById(form_id);
  ASSERT_TRUE(fs);
  EXPECT_THAT(fs->field(0)->Type().GetAutofillAiTypes(),
              ElementsAre(NAME_FIRST));
  EXPECT_THAT(fs->field(1)->Type().GetAutofillAiTypes(),
              ElementsAre(NAME_LAST));
  EXPECT_THAT(fs->field(2)->Type().GetAutofillAiTypes(),
              ElementsAre(PASSPORT_NUMBER, NATIONAL_ID_CARD_NUMBER));
  EXPECT_THAT(fs->field(3)->Type().GetAutofillAiTypes(),
              ElementsAre(PASSPORT_ISSUE_DATE));
  ASSERT_TRUE(fs->field(3)->format_string().has_value());
  EXPECT_EQ(fs->field(3)->format_string()->value, u"D.M.YYYY");
  EXPECT_EQ(fs->field(3)->format_string_source(),
            AutofillFormatStringSource::kModelResult);
}

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

// Ensure that focus events are properly reported to the AutofillFields.
TEST_F(BrowserAutofillManagerTest, OnFocusOnFormField_FocusReporting) {
  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FIRST, .autocomplete_attribute = "given-name"},
           {.role = NAME_LAST, .autocomplete_attribute = "unrecognized"}}});

  // Observe form and retrieve pointers.
  FormsSeen({form});
  const AutofillField* field0 =
      autofill_manager()
          .FindFormAndField(form.global_id(), form.fields()[0].global_id())
          .autofill_field;
  const AutofillField* field1 =
      autofill_manager()
          .FindFormAndField(form.global_id(), form.fields()[1].global_id())
          .autofill_field;
  ASSERT_TRUE(field0);
  ASSERT_TRUE(field1);

  // On page load nothing should be labeled as `was_focused`
  EXPECT_FALSE(field0->was_focused());
  EXPECT_FALSE(field1->was_focused());

  // Focus field0 and verify expectations.
  autofill_manager().OnFocusOnFormField(form, form.fields()[0].global_id(),
                                        AutofillManagerTestApi::pass_key());
  EXPECT_TRUE(field0->was_focused());
  EXPECT_FALSE(field1->was_focused());

  // Focus field1 and verify expectations.
  autofill_manager().OnFocusOnFormField(form, form.fields()[1].global_id(),
                                        AutofillManagerTestApi::pass_key());
  EXPECT_TRUE(field0->was_focused());
  EXPECT_TRUE(field1->was_focused());

  // Simulate that the forms were parsed again.
  FormsSeen({form});

  // Verify that the focus states carry over when the form is parsed again.
  field0 = autofill_manager()
               .FindFormAndField(form.global_id(), form.fields()[0].global_id())
               .autofill_field;
  field1 = autofill_manager()
               .FindFormAndField(form.global_id(), form.fields()[1].global_id())
               .autofill_field;
  ASSERT_TRUE(field0);
  ASSERT_TRUE(field1);

  EXPECT_TRUE(field0->was_focused());
  EXPECT_TRUE(field1->was_focused());
}

// Tests that analyze metrics logging in case JavaScript clears a field
// immediately after it was filled.
class BrowserAutofillManagerClearFieldTest : public BrowserAutofillManagerTest {
 public:
  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();

    // Set up a CC form.
    FormData form = test::GetFormData(
        {.fields = {{.role = CREDIT_CARD_NAME_FULL},
                    {.role = CREDIT_CARD_NUMBER},
                    {.role = CREDIT_CARD_EXP_DATE_4_DIGIT_YEAR}}});

    // Notify BrowserAutofillManager of the form.
    FormsSeen({form});

    // Simulate filling and store the data to be filled in `fill_data_`.
    fill_data_ =
        AutofillFormAndGetResults(form, *form.fields().begin(), MakeGuid(4));
    ASSERT_EQ(3u, fill_data_.fields().size());
    ExpectFilledField("Credit card full name", "cc_name_full", "Elvis Presley",
                      FormControlType::kInputText, fill_data_.fields()[0]);
    ExpectFilledField("Credit card number", "cardNumber", "4234567890123456",
                      FormControlType::kInputText, fill_data_.fields()[1]);
    ExpectFilledField("Credit card expiration date 4-digit year",
                      "cc_exp_date_4_digit_year", "04/2999",
                      FormControlType::kInputText, fill_data_.fields()[2]);
  }

  void SimulateOverrideFieldByJavaScript(size_t field_index,
                                         const std::u16string& new_value) {
    std::u16string old_value = fill_data_.fields()[field_index].value();
    test_api(fill_data_).field(field_index).set_value(new_value);
    autofill_manager().OnJavaScriptChangedAutofilledValue(
        fill_data_, fill_data_.fields()[field_index].global_id(), old_value,
        AutofillManagerTestApi::pass_key());
    test_api(autofill_manager()).RunPendingPostFillTasks();
  }

  // Content of the form.
  FormData fill_data_;

  base::HistogramTester histogram_tester_;

  // Shorter alias of the Autofill.FormEvents we are interested in.
  const autofill_metrics::FormEvent kEvent = autofill_metrics::
      FORM_EVENT_AUTOFILLED_FIELD_CLEARED_BY_JAVASCRIPT_AFTER_FILL_ONCE;
};

// Ensure that we log the appropriate Autofill.FormEvents event if an autofilled
// field is cleared by JavaScript immediately after the filling.
TEST_F(BrowserAutofillManagerClearFieldTest, OneClearedField) {
  // Simulate that JavaScript clears the first field.
  SimulateOverrideFieldByJavaScript(0, u"");

  EXPECT_THAT(histogram_tester_.GetAllSamples("Autofill.FormEvents.CreditCard"),
              base::BucketsInclude(base::Bucket(kEvent, 1)));
}

// Ensure that we log a single Autofill.FormEvents event even if *two*
// autofilled fields are cleared by JavaScript immediately after the filling.
TEST_F(BrowserAutofillManagerClearFieldTest, TwoClearedFields) {
  // Simulate that JavaScript clears the first two field.
  SimulateOverrideFieldByJavaScript(0, u"");
  SimulateOverrideFieldByJavaScript(1, u"");

  EXPECT_THAT(histogram_tester_.GetAllSamples("Autofill.FormEvents.CreditCard"),
              base::BucketsInclude(base::Bucket(kEvent, 1)));
}

// Ensure that we do not log an Autofill.FormEvents event for the case that
// JavaScript modifies an autofilled field but does not clear it.
TEST_F(BrowserAutofillManagerClearFieldTest, ModifiedButDidNotClearField) {
  // Simulate that JavaScript modifies the value of the field but does not clear
  // the field.
  SimulateOverrideFieldByJavaScript(0, u"Elvis Aaron Presley");

  EXPECT_THAT(histogram_tester_.GetAllSamples("Autofill.FormEvents.CreditCard"),
              base::BucketsInclude(base::Bucket(kEvent, 0)));
}

// Ensure that we do not log an appropriate Autofill.FormEvents event if an
// autofilled field is cleared by JavaScript too long after it was filled.
TEST_F(BrowserAutofillManagerClearFieldTest, NoLoggingAfterDelay) {
  FastForwardBy(base::Seconds(5));

  // Simulate that JavaScript clears the first field.
  SimulateOverrideFieldByJavaScript(0, u"");

  EXPECT_THAT(histogram_tester_.GetAllSamples("Autofill.FormEvents.CreditCard"),
              base::BucketsInclude(base::Bucket(kEvent, 0)));
}

class BrowserAutofillManagerVotingTest : public BrowserAutofillManagerTest {
 public:
  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();

    // All uploads should be expected explicitly.
    EXPECT_CALL(crowdsourcing_manager(), StartUploadRequest).Times(0);

    form_.set_host_frame(autofill_driver().GetFrameToken());
    form_.set_name(u"MyForm");
    form_.set_url(GURL("https://myform.com/form.html"));
    form_.set_action(GURL("https://myform.com/submit.html"));
    form_.set_fields(
        {CreateTestFormField("First Name", "firstname", "",
                             FormControlType::kInputText, "given-name"),
         CreateTestFormField("Last Name", "lastname", "",
                             FormControlType::kInputText, "family-name")});

    // Set up our form data.
    FormsSeen({form_});
  }

  void SimulateTypingFirstNameIntoFirstField() {
    test_api(form_).field(0).set_value(u"Elvis");
    autofill_manager().OnTextFieldValueChanged(
        form_, form_.fields()[0].global_id(), base::TimeTicks::Now(),
        AutofillManagerTestApi::pass_key());
  }

 protected:
  FormData form_;
};

// Ensure that a vote is submitted after a regular form submission.
TEST_F(BrowserAutofillManagerVotingTest, Submission) {
  SimulateTypingFirstNameIntoFirstField();
  EXPECT_CALL(crowdsourcing_manager(),
              StartUploadRequest(
                  FirstElementIs(AllOf(
                      FormSignatureIs(CalculateFormSignature(form_)),
                      FieldsAre(FieldAutofillTypeIs(
                                    {FieldType::NAME_FIRST,
                                     FieldType::CREDIT_CARD_NAME_FIRST}),
                                FieldAutofillTypeIs({FieldType::EMPTY_TYPE})),
                      ObservedSubmissionIs(true))),
                  _, _));
  FormSubmitted(form_);
}

// Test that when modifying the form, a blur vote can be sent for the early
// version and a submission vote can be sent for the final version.
TEST_F(BrowserAutofillManagerVotingTest, DynamicFormSubmission) {
  // 1. Simulate typing.
  SimulateTypingFirstNameIntoFirstField();

  // 2. Simulate removing focus from the form, which triggers a blur vote.
  FormSignature first_form_signature = CalculateFormSignature(form_);
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());

  // 3. Simulate typing into second field
  test_api(form_).field(1).set_value(u"Presley");
  autofill_manager().OnTextFieldValueChanged(
      form_, form_.fields()[1].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());

  // 4. Simulate removing the focus from the form, which generates a second blur
  // vote which should be sent.
  EXPECT_CALL(
      crowdsourcing_manager(),
      StartUploadRequest(
          FirstElementIs(AllOf(
              FormSignatureIs(first_form_signature),
              FieldsAre(
                  FieldAutofillTypeIs({FieldType::NAME_FIRST,
                                       FieldType::CREDIT_CARD_NAME_FIRST}),
                  FieldAutofillTypeIs({FieldType::NAME_LAST,
                                       FieldType::CREDIT_CARD_NAME_LAST,
                                       FieldType::NAME_LAST_SECOND})),
              ObservedSubmissionIs(false))),
          _, _));
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());

  // 5. Grow the form by one field, which changes the form signature.
  test_api(form_).Append(CreateTestFormField(
      "Zip code", "zip", "", FormControlType::kInputText, "postal-code"));
  FormsSeen({form_});

  // 6. Ensure that a form submission triggers votes for the new form.
  // Adding a field should have changed the form signature.
  FormSignature second_form_signature = CalculateFormSignature(form_);
  EXPECT_NE(first_form_signature, second_form_signature);
  // Because the next field after the two names is not a credit card field,
  // field disambiguation removes the credit card name votes.
  EXPECT_CALL(
      crowdsourcing_manager(),
      StartUploadRequest(
          FirstElementIs(AllOf(
              FormSignatureIs(second_form_signature),
              FieldsAre(FieldAutofillTypeIs({FieldType::NAME_FIRST}),
                        FieldAutofillTypeIs({FieldType::NAME_LAST,
                                             FieldType::NAME_LAST_SECOND}),
                        FieldAutofillTypeIs({FieldType::EMPTY_TYPE})),
              ObservedSubmissionIs(true))),
          _, _));
  FormSubmitted(form_);
}

// Test that if the form changes between the query and the submission (without
// the change being reported via `FormsSeen()`), the upload carries the
// query-time `form_signature()` and the query-time
// `structural_form_signature()`, not the signatures of the submitted form.
TEST_F(BrowserAutofillManagerVotingTest,
       SubmissionOfChangedFormUsesQueryTimeSignatures) {
  SimulateTypingFirstNameIntoFirstField();
  const FormSignature query_form_signature = CalculateFormSignature(form_);
  const FormSignature query_structural_signature =
      CalculateStructuralFormSignature(form_);

  // Grow the form by one field without notifying the manager via FormsSeen(),
  // e.g. because a script inserted the field right before the submission.
  test_api(form_).Append(CreateTestFormField(
      "Zip code", "zip", "", FormControlType::kInputText, "postal-code"));
  ASSERT_NE(query_form_signature, CalculateFormSignature(form_));
  ASSERT_NE(query_structural_signature,
            CalculateStructuralFormSignature(form_));

  EXPECT_CALL(crowdsourcing_manager(),
              StartUploadRequest(
                  FirstElementIs(AllOf(
                      FormSignatureIs(query_form_signature),
                      StructuralFormSignatureIs(query_structural_signature),
                      ObservedSubmissionIs(true))),
                  _, _));
  FormSubmitted(form_);
}

// Ensure that a blur votes is sent after a navigation.
TEST_F(BrowserAutofillManagerVotingTest, BlurVoteOnNavigation) {
  SimulateTypingFirstNameIntoFirstField();

  // Simulate removing focus from form, which triggers a blur vote.
  EXPECT_CALL(crowdsourcing_manager(),
              StartUploadRequest(
                  FirstElementIs(AllOf(
                      FormSignatureIs(CalculateFormSignature(form_)),
                      FieldsAre(FieldAutofillTypeIs(
                                    {FieldType::NAME_FIRST,
                                     FieldType::CREDIT_CARD_NAME_FIRST}),
                                FieldAutofillTypeIs({FieldType::EMPTY_TYPE})),
                      ObservedSubmissionIs(false))),
                  _, _));
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());

  // Simulate a navigation. This is when the vote is sent.
  autofill_client().GetAutofillDriverFactory().Reset(autofill_driver());
}

// Ensure that a submission vote blocks sending a blur vote for the same form
// signature.
TEST_F(BrowserAutofillManagerVotingTest, NoBlurVoteOnSubmission) {
  SimulateTypingFirstNameIntoFirstField();

  // Simulate removing focus from form, which enqueues a blur vote. The blur
  // vote will be ignored and only the submission will be sent.
  autofill_manager().OnFocusOnNonFormField(AutofillManagerTestApi::pass_key());
  EXPECT_CALL(crowdsourcing_manager(),
              StartUploadRequest(
                  FirstElementIs(AllOf(
                      FormSignatureIs(CalculateFormSignature(form_)),
                      FieldsAre(FieldAutofillTypeIs(
                                    {FieldType::NAME_FIRST,
                                     FieldType::CREDIT_CARD_NAME_FIRST}),
                                FieldAutofillTypeIs({FieldType::EMPTY_TYPE})),
                      ObservedSubmissionIs(true))),
                  _, _));
  FormSubmitted(form_);
}

// Test that the call is properly forwarded to its SingleFieldFillRouter.
TEST_F(BrowserAutofillManagerTest, OnSingleFieldSuggestionSelected) {
  std::u16string test_value = u"TestValue";
  FormData form = test::CreateTestAddressFormData();
  FormFieldData& field = test_api(form).field(0);

  Suggestion autocomplete_suggestion(test_value,
                                     SuggestionType::kAutocompleteEntry);
  EXPECT_CALL(single_field_fill_router(),
              OnSingleFieldSuggestionSelected(autocomplete_suggestion));

  autofill_manager().OnSingleFieldSuggestionSelected(
      autocomplete_suggestion, form.global_id(), field.global_id());

  EXPECT_CALL(single_field_fill_router(),
              OnSingleFieldSuggestionSelected(autocomplete_suggestion));

  autofill_manager().OnSingleFieldSuggestionSelected(
      autocomplete_suggestion, form.global_id(), field.global_id());

  Suggestion iban_suggestion(test_value, SuggestionType::kIbanEntry);
  EXPECT_CALL(single_field_fill_router(),
              OnSingleFieldSuggestionSelected(iban_suggestion));

  autofill_manager().OnSingleFieldSuggestionSelected(
      iban_suggestion, form.global_id(), field.global_id());

  Suggestion merchant_promo_suggestion(test_value,
                                       SuggestionType::kMerchantPromoCodeEntry);
  EXPECT_CALL(single_field_fill_router(),
              OnSingleFieldSuggestionSelected(merchant_promo_suggestion));

  autofill_manager().OnSingleFieldSuggestionSelected(
      merchant_promo_suggestion, form.global_id(), field.global_id());
}

// Test that we correctly fill an address form and update the used profile.
TEST_F(BrowserAutofillManagerTest, FillAddressForm_UpdateProfile) {
  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_FULL, .autocomplete_attribute = "name"},
                  {.role = ADDRESS_HOME_LINE1,
                   .autocomplete_attribute = "address-line1"}}});
  FormsSeen({form});

  // Create a profile and add it to the PDM.
  personal_data().test_address_data_manager().ClearProfiles();
  AutofillProfile profile = test::GetFullProfile();
  profile.usage_history().set_use_date(base::Time::Now());
  profile.usage_history().set_use_count(1u);
  personal_data().address_data_manager().AddProfile(profile);
  const AutofillProfile* pdm_profile =
      personal_data().address_data_manager().GetProfileByGUID(profile.guid());
  ASSERT_TRUE(pdm_profile);

  FastForwardBy(base::Hours(1));
  const base::Time hour_later = base::Time::Now();

  AutofillForm(form, form.fields()[0], pdm_profile->guid());
  EXPECT_EQ(2U, pdm_profile->usage_history().use_count());
  EXPECT_LE(hour_later, pdm_profile->usage_history().use_date());
}

// Tests that `ProfileTokenQuality` is correctly integrated into
// `AutofillProfile` and that on form submit, observations are collected.
TEST_F(BrowserAutofillManagerTest, FillAddressForm_CollectObservations) {
  personal_data().test_address_data_manager().ClearProfiles();
  AutofillProfile profile = test::GetFullProfile();
  // This is needed to not get an update prompt that would compromise the test.
  test_api(profile).set_record_type(AutofillProfile::RecordType::kAccount);
  test_api(profile.token_quality()).disable_randomization();
  personal_data().address_data_manager().AddProfile(profile);
  const AutofillProfile* pdm_profile =
      personal_data().address_data_manager().GetProfileByGUID(profile.guid());
  ASSERT_TRUE(pdm_profile);

  // Create and fill an address form with the `profile`.
  FormData form =
      test::GetFormData({.fields = {{.role = NAME_FULL},
                                    {.role = ADDRESS_HOME_LINE1},
                                    {.role = ADDRESS_HOME_COUNTRY}}});
  FormsSeen({form});
  FormData filled_form =
      AutofillFormAndGetResults(form, form.fields()[0], pdm_profile->guid());

  // Expect that no observations for any of the form's types were collected yet.
  const FormStructure* form_structure =
      autofill_manager().FindCachedFormById(form.global_id());
  EXPECT_TRUE(std::ranges::all_of(
      *form_structure,
      [&pdm_profile](const std::unique_ptr<AutofillField>& field) {
        return pdm_profile->token_quality()
            .GetObservationTypesForFieldType(field->Type().GetAddressType())
            .empty();
      }));
  // Submit the form and expect observations for all of the form's types. This
  // updates the `profile` in `personal_data()`, invalidating the pointer.
  FormSubmitted(filled_form);
  pdm_profile =
      personal_data().address_data_manager().GetProfileByGUID(profile.guid());
  ASSERT_TRUE(pdm_profile);
  EXPECT_TRUE(std::ranges::none_of(
      *form_structure,
      [&pdm_profile](const std::unique_ptr<AutofillField>& field) {
        return pdm_profile->token_quality()
            .GetObservationTypesForFieldType(field->Type().GetAddressType())
            .empty();
      }));
}

#if !BUILDFLAG(IS_IOS)
TEST_F(BrowserAutofillManagerTest,
       AddressSuggestionOnTyping_ShownWhenNoOtherSuggestionExists) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAddressSuggestionsOnTyping};
  AutofillProfile profile(i18n_model_definition::kLegacyHierarchyCountryCode);
  const std::u16string address_home_line1 = u"sherman wallaby 42 sidney";
  profile.SetInfo(ADDRESS_HOME_LINE1, address_home_line1,
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().test_address_data_manager().ClearProfiles();
  personal_data().test_address_data_manager().AddProfile(profile);

  // Note the value is the first 3 characters of the `ADDRESS_HOME_LINE1` value.
  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1, .value = u"she"}}});
  // Autocomplete suggestions (and all others for that matter) should be empty
  // in order to `SuggestionType::kAddressEntryOnTyping` to exist.
  EXPECT_CALL(merchant_promo_code_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(iban_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(Return(false));
  EXPECT_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillRepeatedly(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });
  FormsSeen({form});
  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  const std::vector<Suggestion>& suggestions =
      external_delegate()->suggestions();
  ASSERT_THAT(suggestions, Not(IsEmpty()));
  // Assert that the first suggestion is of type
  // `SuggestionType::kAddressEntryOnTyping` and its text is the profile value
  // for `ADDRESS_HOME_LINE1`.
  EXPECT_THAT(suggestions[0],
              EqualsSuggestion(SuggestionType::kAddressEntryOnTyping,
                               address_home_line1));
}
#endif  // !BUILDFLAG(IS_IOS)

// Tests that the form signatures of import-worthy forms submitted shortly after
// another (within a 5 minutes time window) are set accordingly in their form
// associations. Regression test for crbug.com/395812863.
TEST_F(BrowserAutofillManagerTest,
       FormAssociationSetOnFilledAndSubmittedForms) {
  // Prevent the test from triggering a migration prompt.
  personal_data()
      .test_address_data_manager()
      .SetIsEligibleForAddressAccountStorage(false);
  // The `url` of the forms created in this test. Forms need to share the same
  // origin to be associated with each other.
  const GURL url = GURL("https://myform.com/form.html");
  // Used for setting `unique_id` in `CreateTestAddressFormData()` that will
  // make the form's signature unique.
  size_t address_form_unique_id = 0;
  // Creates an address or credit card form, fills and submits it. Lastly,
  // returns a pointer to the `FormStructure`.
  auto create_fill_submit_and_find_cached_form =
      [this, &url, &address_form_unique_id](
          bool is_credit_card_form) -> const FormStructure* {
    FormData form = is_credit_card_form
                        ? CreateTestCreditCardFormData(/*is_https=*/true,
                                                       /*use_month_type=*/false)
                        : CreateTestAddressFormData(
                              base::NumberToString(++address_form_unique_id));
    form.set_url(url);
    form.set_main_frame_origin(url::Origin::Create(url));

    FormsSeen({form});

    FormData filled_form = AutofillFormAndGetResults(
        form, form.fields()[0],
        is_credit_card_form ? MakeGuid(4) : kElvisProfileGuid);

    FormSubmitted(filled_form);

    return autofill_manager().FindCachedFormById(filled_form.global_id());
  };

  const FormStructure::FormAssociations& last_uploaded_form_associations =
      autofill_client()
          .GetVotesUploader()
          .get_last_uploaded_form_associations();

  // After the `first_address_form` was submitted, expect that its form
  // signature is set to the `last_address_form_submitted` on its form
  // associations.
  const FormStructure* first_address_form =
      create_fill_submit_and_find_cached_form(/*is_credit_card_form=*/false);
  ASSERT_TRUE(first_address_form);
  EXPECT_THAT(last_uploaded_form_associations.last_address_form_submitted,
              Optional(first_address_form->form_signature()));
  EXPECT_EQ(last_uploaded_form_associations.second_last_address_form_submitted,
            std::nullopt);
  EXPECT_EQ(last_uploaded_form_associations.last_credit_card_form_submitted,
            std::nullopt);

  // After the `second_address_form` was submitted, expect that its form
  // signature is set to the `last_address_form_submitted` on its form
  // associations. The signature of the `first_address_form` is expected to be
  // the `second_last_address_form_signature` now.
  const FormStructure* second_address_form =
      create_fill_submit_and_find_cached_form(/*is_credit_card_form=*/false);
  ASSERT_TRUE(second_address_form);
  EXPECT_THAT(last_uploaded_form_associations.last_address_form_submitted,
              Optional(second_address_form->form_signature()));
  EXPECT_THAT(
      last_uploaded_form_associations.second_last_address_form_submitted,
      Optional(first_address_form->form_signature()));
  EXPECT_EQ(last_uploaded_form_associations.last_credit_card_form_submitted,
            std::nullopt);

  // Expect that `last_credit_card_form_submitted` is also set with the form
  // submission of the `credit_card_form`. The address form signatures are
  // expected to be set before.
  const FormStructure* credit_card_form =
      create_fill_submit_and_find_cached_form(/*is_credit_card_form=*/true);
  ASSERT_TRUE(credit_card_form);
  EXPECT_THAT(last_uploaded_form_associations.last_address_form_submitted,
              Optional(second_address_form->form_signature()));
  EXPECT_THAT(
      last_uploaded_form_associations.second_last_address_form_submitted,
      Optional(first_address_form->form_signature()));
  EXPECT_THAT(last_uploaded_form_associations.last_credit_card_form_submitted,
              Optional(credit_card_form->form_signature()));
}

// Test that the BAM queries the password delegate as soon as it's present.
TEST_F(BrowserAutofillManagerTest, QueriesDelegateWhenGeneratingSuggestions) {
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

#if !BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(password_delegate(), ShowSuggestions);
#else   // BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(password_delegate(), ShowKeyboardReplacingSurface);
#endif  // !BUILDFLAG(IS_ANDROID)

  OnAskForValuesToFill(form, form.fields()[0],
                       AutofillSuggestionTriggerSource::kTextFieldValueChanged,
                       PasswordSuggestionRequest({}, form,
                                                 /*username_field_id=*/{},
                                                 /*password_field_id=*/{}));
}

class BrowserAutofillManagerOtpSuggestionsTest
    : public BrowserAutofillManagerTest {
 protected:
  void SetUp() override {
    BrowserAutofillManagerTest::SetUp();
    otp_manager_ = static_cast<MockOtpManager*>(
        test_api(autofill_manager())
            .set_otp_manager(std::make_unique<NiceMock<MockOtpManager>>()));
  }
  void TearDown() override {
    otp_manager_ = nullptr;
    BrowserAutofillManagerTest::TearDown();
  }

  MockOtpManager& otp_manager() { return *otp_manager_; }

  FormData CreateAndSeeOtpForm() {
    FormData form = test::GetFormData(
        {.fields = {
             {.label = u"Enter one time code",
              .form_control_type = FormControlType::kInputText},
         }});
    auto form_structure = std::make_unique<FormStructure>(form);
    form_structure->field(0)->set_heuristic_type(
        HeuristicSource::kPasswordManagerMachineLearning,
        FieldType::ONE_TIME_CODE);
    test_api(autofill_manager())
        .AddSeenFormStructure(std::move(form_structure));
    return form;
  }

 private:
  raw_ptr<MockOtpManager> otp_manager_ = nullptr;
};

TEST_F(BrowserAutofillManagerOtpSuggestionsTest, OtpSuggestions) {
  FormData form =
      test::GetFormData({.fields = {
                             {.label = u"Enter one time code",
                              .form_control_type = FormControlType::kInputText},
                             {.label = u"Enter captcha",
                              .form_control_type = FormControlType::kInputText},
                         }});

  // Simulate form parsing results.
  auto form_structure = std::make_unique<FormStructure>(form);
  form_structure->field(0)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning,
      FieldType::ONE_TIME_CODE);
  test_api(autofill_manager()).AddSeenFormStructure(std::move(form_structure));

  // Check that suggestions are offered for the first field if the OTP delegate
  // suggests that.
  const std::vector<one_time_tokens::OneTimeToken> otp_tokens = {
      one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    "123456", base::TimeTicks::Now())};
  EXPECT_CALL(otp_manager(), GetOtpSuggestions)
      .WillOnce(RunOnceCallback<2>(otp_tokens));
  OnAskForValuesToFill(form, form.fields()[0]);
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());

  // Also check that there are no suggestions for the second field.
  OnAskForValuesToFill(form, form.fields()[1]);
  external_delegate()->CheckNoSuggestions(form.fields()[1].global_id());
}

TEST_F(BrowserAutofillManagerOtpSuggestionsTest, GmailOtpSuggestions) {
  FormData form = CreateAndSeeOtpForm();

  const std::vector<one_time_tokens::OneTimeToken> otp_tokens = {
      one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kGmail,
                                    "123456", base::TimeTicks::Now(),
                                    "sender@example.com")};
  EXPECT_CALL(otp_manager(), GetOtpSuggestions)
      .WillOnce(RunOnceCallback<2>(otp_tokens));

  OnAskForValuesToFill(form, form.fields()[0]);

  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                              SuggestionType::kGmailOneTimePasswordEntry,
                              u"123456", Suggestion::Icon::kMailAsterisk,
                              {{Suggestion::Text(u"sender@example.com")}}),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kOpenGmailForOtps)));
}

TEST_F(BrowserAutofillManagerOtpSuggestionsTest, OtpFilling) {
  FormData form = CreateAndSeeOtpForm();

  std::u16string otp_value = u"123456";
  OtpFillData otp_fill_data = {{form.fields()[0].global_id(), otp_value}};

  // Prepare to intercept the request to the renderer to fill the data.
  absl::flat_hash_map<FieldGlobalId, FieldType> expected_types = {
      {form.fields()[0].global_id(), ONE_TIME_CODE}};
  std::vector<FormFieldData> filled_fields;
  EXPECT_CALL(autofill_driver(),
              ApplyFormAction(mojom::FormActionType::kFill,
                              mojom::ActionPersistence::kFill, _, _, _, _,
                              expected_types))
      .WillOnce(DoAll(SaveArgElementsTo<2>(&filled_fields),
                      Return(base::flat_set<FieldGlobalId>{})));

  // Ask to fill the form.
  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields()[0].global_id(), FillingProduct::kOneTimePassword,
      &otp_fill_data, AutofillTriggerSource::kPopup,
      /*require_user_confirmation=*/false, /*blocked_fields=*/{});

  // Verify that the right data is sent to the renderer.
  ASSERT_EQ(1u, filled_fields.size());
  EXPECT_EQ(form.fields()[0].global_id(), filled_fields[0].global_id());
  EXPECT_EQ(otp_value, filled_fields[0].value());
}

// Test that OTP suggestions are silently suppressed on insecure contexts.
TEST_F(BrowserAutofillManagerOtpSuggestionsTest,
       OtpSuggestions_InsecureContext) {
  autofill_client().set_last_committed_primary_main_frame_url(
      GURL("http://example.com"));

  FormData form = CreateAndSeeOtpForm();

  // We should NOT call GetOtpSuggestions on the manager.
  EXPECT_CALL(otp_manager(), GetOtpSuggestions).Times(0);

  ON_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillByDefault(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  OnAskForValuesToFill(form, form.fields()[0]);

  // We expect no suggestions.
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
}

// Parameterized on whether `kAutofillNewSuggestionGeneration` is enabled.
class BrowserAutofillManagerOtpTypedValueTest
    : public BrowserAutofillManagerOtpSuggestionsTest,
      public WithParamInterface<bool> {
 public:
  BrowserAutofillManagerOtpTypedValueTest() {
    feature_list_.InitWithFeatureState(
        features::kAutofillNewSuggestionGeneration, GetParam());
  }

 protected:
  FormData SetUpOtpFormWithTokens(
      std::vector<one_time_tokens::OneTimeToken> tokens) {
    FormData form = CreateAndSeeOtpForm();
    ON_CALL(otp_manager(), GetOtpSuggestions)
        .WillByDefault(
            base::test::RunOnceCallbackRepeatedly<2>(std::move(tokens)));
    ON_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
        .WillByDefault(
            [](const FormData& form, const FormStructure* form_structure,
               const FormFieldData& field, const AutofillField* autofill_field,
               const AutofillClient& client,
               SingleFieldFillRouter::OnSuggestionsReturnedCallback
                   on_suggestions_returned) {
              std::move(on_suggestions_returned).Run(field.global_id(), {});
            });
    return form;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that OTP suggestions (both SMS and Gmail) and the resulting suggestion
// availability state are unaffected by the trigger field's value or
// renderer-reported autofilled state on both legacy and new suggestion
// generation paths, and that no suggestions are returned when no OTPs exist.
TEST_P(BrowserAutofillManagerOtpTypedValueTest,
       OtpSuggestionsIgnoreFieldValue) {
  FormData form = SetUpOtpFormWithTokens(
      {one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                     "083203", base::TimeTicks::Now()),
       one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kGmail,
                                     "083203", base::TimeTicks::Now(),
                                     "sender@example.com")});

  for (const auto& [field_value, is_autofilled] :
       std::vector<std::pair<std::u16string, bool>>{{u"", false},
                                                    {u"08", false},
                                                    {u"12", false},
                                                    {u"083203", false},
                                                    {u"083203", true},
                                                    {u"083-203", true}}) {
    SCOPED_TRACE(testing::Message()
                 << "field_value=" << base::UTF16ToUTF8(field_value)
                 << ", is_autofilled=" << is_autofilled);
    external_delegate()->OnAutofillAvailabilityEvent(
        mojom::AutofillSuggestionAvailability::kNoSuggestions);
    ASSERT_FALSE(
        external_delegate()->has_suggestions_available_on_field_focus());
    test_api(form).field(0).set_value(field_value);
    test_api(form).field(0).set_is_autofilled_according_to_renderer(
        is_autofilled);
    OnAskForValuesToFill(
        form, form.fields()[0],
        AutofillSuggestionTriggerSource::kTextFieldValueChanged);
    EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
    EXPECT_TRUE(autofill_client().IsShowingAutofillPopup());
    EXPECT_THAT(
        external_delegate()->suggestions(),
        ElementsAre(
            EqualsSuggestion(SuggestionType::kOneTimePasswordEntry, u"083203"),
            EqualsSuggestion(SuggestionType::kGmailOneTimePasswordEntry,
                             u"083203"),
            EqualsSuggestion(SuggestionType::kSeparator),
            EqualsSuggestion(SuggestionType::kOpenGmailForOtps)));
    external_delegate()->OnSuggestionsShown(external_delegate()->suggestions(),
                                            {});
    EXPECT_TRUE(
        external_delegate()->has_suggestions_available_on_field_focus());
  }

  // When no OTP is available, no suggestions are returned and availability is
  // cleared.
  ON_CALL(otp_manager(), GetOtpSuggestions)
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<2>(
          std::vector<one_time_tokens::OneTimeToken>{}));
  test_api(form).field(0).set_value(u"08");
  test_api(form).field(0).set_is_autofilled_according_to_renderer(false);
  OnAskForValuesToFill(form, form.fields()[0],
                       AutofillSuggestionTriggerSource::kTextFieldValueChanged);
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
  EXPECT_FALSE(external_delegate()->has_suggestions_available_on_field_focus());
}

// Tests that when `kAutofillSkipOtpFieldValueMatching` is disabled, OTP
// suggestions and suggestion availability depend on the trigger field's typed
// value: an OTP completing the prefix is offered, while a contradicting value
// clears suggestions and availability.
TEST_P(BrowserAutofillManagerOtpTypedValueTest,
       OtpSuggestionsAreMatchedAgainstTypedValue) {
  base::test::ScopedFeatureList disable_skip_matching;
  disable_skip_matching.InitAndDisableFeature(
      features::kAutofillSkipOtpFieldValueMatching);
  FormData form = SetUpOtpFormWithTokens(
      {one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                     "083203", base::TimeTicks::Now())});

  test_api(form).field(0).set_value(u"08");
  OnAskForValuesToFill(form, form.fields()[0],
                       AutofillSuggestionTriggerSource::kTextFieldValueChanged);
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                  SuggestionType::kOneTimePasswordEntry, u"083203")));
  external_delegate()->OnSuggestionsShown(external_delegate()->suggestions(),
                                          {});
  EXPECT_TRUE(external_delegate()->has_suggestions_available_on_field_focus());

  test_api(form).field(0).set_value(u"12");
  OnAskForValuesToFill(form, form.fields()[0],
                       AutofillSuggestionTriggerSource::kTextFieldValueChanged);
  external_delegate()->CheckNoSuggestions(form.fields()[0].global_id());
  EXPECT_FALSE(external_delegate()->has_suggestions_available_on_field_focus());
}

INSTANTIATE_TEST_SUITE_P(,
                         BrowserAutofillManagerOtpTypedValueTest,
                         testing::Bool());

// Tests that triggering suggestions with `kGmailOneTimePasswordAvailable`
// queries the `OtpManager` and returns OTP suggestions.
TEST_F(BrowserAutofillManagerOtpSuggestionsTest,
       GmailOneTimePasswordAvailable_GeneratesOtpSuggestions) {
  FormData form = CreateAndSeeOtpForm();

  EXPECT_CALL(otp_manager(), GetOtpSuggestions)
      .WillOnce(RunOnceCallback<2>(std::vector{CreateOneTimeToken()}));

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);

  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                  SuggestionType::kOneTimePasswordEntry, u"123456")));
}

// Tests that triggering suggestions with `kGmailOneTimePasswordAvailable`
// routes to `FillingProduct::kOneTimePassword` in
// `GetFillingProductsToSuggest()` when `kAutofillNewSuggestionGeneration` is
// enabled.
TEST_F(BrowserAutofillManagerOtpSuggestionsTest,
       GmailOneTimePasswordAvailable_NewSuggestionGeneration) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillNewSuggestionGeneration};
  base::HistogramTester histogram_tester;

  FormData form = CreateAndSeeOtpForm();

  EXPECT_CALL(otp_manager(), GetOtpSuggestions)
      .WillOnce(RunOnceCallback<2>(std::vector{CreateOneTimeToken()}));

  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);

  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                  SuggestionType::kOneTimePasswordEntry, u"123456")));
  histogram_tester.ExpectBucketCount(
      "Autofill.SuggestionGeneration.GeneratedFillingProduct",
      FillingProduct::kOneTimePassword, 1);
}

// Tests that `kGmailOneTimePasswordAvailable` can replace currently showing
// suggestions (i.e. `CanReplaceCurrentSuggestions()` returns true).
TEST_F(BrowserAutofillManagerOtpSuggestionsTest,
       GmailOneTimePasswordAvailable_CanReplaceCurrentSuggestions) {
  const FormData address_form = CreateTestAddressFormData();
  ASSERT_FALSE(address_form.fields().empty());
  FormsSeen({address_form});

  // Trigger address suggestions and verify popup is showing.
  OnAskForValuesToFill(
      address_form, address_form.fields()[0],
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  ASSERT_TRUE(autofill_client().IsShowingAutofillPopup());
  ASSERT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kFormControlElementClicked);

  // Now an OTP arrives in the background for an OTP field.
  FormData otp_form = CreateAndSeeOtpForm();
  EXPECT_CALL(otp_manager(), GetOtpSuggestions)
      .WillOnce(RunOnceCallback<2>(std::vector{CreateOneTimeToken()}));

  OnAskForValuesToFill(
      otp_form, otp_form.fields()[0],
      AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);

  EXPECT_TRUE(autofill_client().IsShowingAutofillPopup());
  EXPECT_TRUE(external_delegate()->on_suggestions_returned_seen());
  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                  SuggestionType::kOneTimePasswordEntry, u"123456")));
}

// Tests that when Gmail OTP suggestions are showing, lower-priority nudges
// like `kComposeDelayedProactiveNudge` cannot replace them.
TEST_F(BrowserAutofillManagerOtpSuggestionsTest,
       GmailOneTimePasswordAvailable_ComposeDelayedNudgeDoesNotHide) {
  FormData form = CreateAndSeeOtpForm();

  EXPECT_CALL(otp_manager(), GetOtpSuggestions)
      .WillOnce(RunOnceCallback<2>(std::vector{CreateOneTimeToken()}));

  // Trigger suggestions with Gmail OTP.
  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);

  EXPECT_TRUE(autofill_client().IsShowingAutofillPopup());
  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                  SuggestionType::kOneTimePasswordEntry, u"123456")));

  // Trigger suggestions with `kComposeDelayedProactiveNudge`.
  // This should be ignored because Gmail OTP suggestions are already showing
  // and `CanReplaceCurrentSuggestions()` returns false for this nudge.
  OnAskForValuesToFill(
      form, form.fields()[0],
      AutofillSuggestionTriggerSource::kComposeDelayedProactiveNudge);

  EXPECT_TRUE(autofill_client().IsShowingAutofillPopup());
  EXPECT_EQ(external_delegate()->trigger_source(),
            AutofillSuggestionTriggerSource::kGmailOneTimePasswordAvailable);
  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(
                  SuggestionType::kOneTimePasswordEntry, u"123456")));
}

// Tests that FillOrPreviewForm correctly passes the blocked_fields to the
// FormFiller.
TEST_F(BrowserAutofillManagerTest, FillOrPreviewForm_BlockedFields) {
  FormData form = CreateTestAddressFormData();
  FormsSeen({form});

  AutofillProfile profile = test::GetFullProfile();
  base::flat_set<FieldGlobalId> blocked_fields = {form.fields()[1].global_id()};

  // We expect ApplyFormAction to be called for only the non-blocked fields.
  // The second field (index 1) is blocked. All other fields should be filled.
  absl::flat_hash_map<FieldGlobalId, FieldType> expected_types = {
      {form.fields()[0].global_id(), NAME_FIRST},
      {form.fields()[2].global_id(), NAME_LAST},
      {form.fields()[3].global_id(), ADDRESS_HOME_LINE1},
      {form.fields()[4].global_id(), ADDRESS_HOME_LINE2},
      {form.fields()[5].global_id(), ADDRESS_HOME_CITY},
      {form.fields()[6].global_id(), ADDRESS_HOME_STATE},
      {form.fields()[7].global_id(), ADDRESS_HOME_ZIP},
      {form.fields()[8].global_id(), ADDRESS_HOME_COUNTRY},
      {form.fields()[9].global_id(), PHONE_HOME_CITY_AND_NUMBER},
      {form.fields()[10].global_id(), EMAIL_ADDRESS}};

  EXPECT_CALL(autofill_driver(),
              ApplyFormAction(mojom::FormActionType::kFill,
                              mojom::ActionPersistence::kFill, _, _, _, _,
                              expected_types));

  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields()[0].global_id(), FillingProduct::kAddress, &profile,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/false,
      blocked_fields);
}

// Tests that blocked_fields are preserved through the asynchronous credit
// card fetch flow.
TEST_F(BrowserAutofillManagerTest,
       FillOrPreviewCreditCardForm_PreservesBlockedFieldsAsync) {
  FormData form = CreateTestCreditCardFormData(/*is_https=*/true,
                                               /*use_month_type=*/false);
  FormsSeen({form});

  CreditCard card = test::GetMaskedServerCard();
  CreditCard full_card = test::GetFullServerCard();
  base::flat_set<FieldGlobalId> blocked_fields = {form.fields()[1].global_id()};

  // Mock FetchCreditCard to run the callback with the full card.
  EXPECT_CALL(cc_access_manager(),
              FetchCreditCard(&card, /*require_user_confirmation=*/true, _))
      .WillOnce(base::test::RunOnceCallback<2>(full_card));

  // We expect ApplyFormAction to be called with only the non-blocked fields.
  // The second field (index 1) is blocked.
  absl::flat_hash_map<FieldGlobalId, FieldType> expected_types = {
      {form.fields()[0].global_id(), CREDIT_CARD_NAME_FULL},
      {form.fields()[2].global_id(), CREDIT_CARD_EXP_MONTH},
      {form.fields()[3].global_id(), CREDIT_CARD_EXP_4_DIGIT_YEAR}};

  EXPECT_CALL(autofill_driver(),
              ApplyFormAction(mojom::FormActionType::kFill,
                              mojom::ActionPersistence::kFill, _, _, _, _,
                              expected_types));

  autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, form.global_id(),
      form.fields()[0].global_id(), FillingProduct::kCreditCard, &card,
      AutofillTriggerSource::kPopup, /*require_user_confirmation=*/true,
      blocked_fields);
}

class BrowserAutofillManagerSuggestionMergingTest
    : public BrowserAutofillManagerTest {
 protected:
  static SuggestionGenerator::ReturnedSuggestions WithAddressFooter(
      std::vector<Suggestion> suggestions) {
    suggestions.emplace_back(SuggestionType::kSeparator);
    suggestions.emplace_back(SuggestionType::kManageAddress);
    return {SuggestionGenerator::SuggestionDataSource::kAddress,
            std::move(suggestions)};
  }

 private:
  base::test::ScopedFeatureList feature_list{
      features::kAutofillMergeAddressAndAutocompleteEmailSuggestions};
};

// Tests that the merging logic forwards the address suggestions if there are no
// other suggestions that they can be merged with.
TEST_F(BrowserAutofillManagerSuggestionMergingTest, AddressOnly) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(),
          {WithAddressFooter({Suggestion(SuggestionType::kAddressEntry)})});

  EXPECT_THAT(external_delegate()->suggestions(),
              SuggestionVectorIdsAre(SuggestionType::kAddressEntry,
                                     SuggestionType::kSeparator,
                                     SuggestionType::kManageAddress));
}

// Tests that address and passkey suggestions can be merged, with address
// suggestions coming first.
TEST_F(BrowserAutofillManagerSuggestionMergingTest, AddressAndPasskey) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      WithAddressFooter({Suggestion(SuggestionType::kAddressEntry)}),
      {SuggestionGenerator::SuggestionDataSource::kPasskey,
       {Suggestion(SuggestionType::kWebauthnCredential)}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  EXPECT_THAT(external_delegate()->suggestions(),
              SuggestionVectorIdsAre(SuggestionType::kAddressEntry,
                                     SuggestionType::kSeparator,
                                     SuggestionType::kManageAddress,
                                     SuggestionType::kWebauthnCredential));
}

// Tests that address and autocomplete suggestions can be merged for email
// fields if there are valid email addresses in the autocomplete entries.
TEST_F(BrowserAutofillManagerSuggestionMergingTest,
       AddressAndAutocomplete_EmailField) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});
  autofill_manager().AddSeenForm(form, {EMAIL_ADDRESS});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      WithAddressFooter({test::CreateAutofillSuggestion(
          SuggestionType::kAddressEntry, u"Mail@example.com")}),
      {SuggestionGenerator::SuggestionDataSource::kAutocomplete,
       {// This autocomplete entry will be filtered out because it is not a
        // valid email format.
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"xyz"),
        // This autocomplete entry is a valid and unique suggestion and should
        // be added to the address entries.
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"example@mail.org"),
        // This autocomplete entry will be filtered out because it is
        // (case-insensitive) equal to an existing suggestion.
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"mail@example.com")}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntry,
                                           u"Mail@example.com",
                                           /*is_main_text_primary=*/false),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kAutocompleteEntry,
                                           u"example@mail.org",
                                           /*is_main_text_primary=*/false),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests that the number of autocomplete suggestions is limited when merging
// address and autocomplete suggestions for email fields.
TEST_F(BrowserAutofillManagerSuggestionMergingTest,
       AddressAndAutocomplete_EmailField_SuggestionLimit) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});
  autofill_manager().AddSeenForm(form, {EMAIL_ADDRESS});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      WithAddressFooter(std::vector<Suggestion>(
          8U, Suggestion(SuggestionType::kAddressEntry))),
      {SuggestionGenerator::SuggestionDataSource::kAutocomplete,
       {test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"one@example.com"),
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"two@example.com"),
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"three@example.com"),
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"four@example.com")}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  const std::vector<Suggestion> result = external_delegate()->suggestions();
  // All address entries should be in the final suggestions.
  EXPECT_THAT(base::span(result).first(8U),
              Each(EqualsSuggestion(SuggestionType::kAddressEntry)));
  // Remaining entries should contain only the top three Autocomplete
  // suggestions.
  EXPECT_THAT(base::span(result).subspan(8U),
              ElementsAre(EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kAutocompleteEntry,
                                           u"one@example.com",
                                           /*is_main_text_primary=*/false),
                          EqualsSuggestion(SuggestionType::kAutocompleteEntry,
                                           u"two@example.com",
                                           /*is_main_text_primary=*/false),
                          EqualsSuggestion(SuggestionType::kAutocompleteEntry,
                                           u"three@example.com",
                                           /*is_main_text_primary=*/false),
                          EqualsSuggestion(SuggestionType::kSeparator),
                          EqualsSuggestion(SuggestionType::kManageAddress)));
}

// Tests that autocomplete and address suggestions are not merged when the
// trigger field is not an email field.
TEST_F(BrowserAutofillManagerSuggestionMergingTest,
       AddressAndAutocomplete_NonEmailField) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});
  autofill_manager().AddSeenForm(form, {NAME_FIRST});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      {SuggestionGenerator::SuggestionDataSource::kAddress,
       {test::CreateAutofillSuggestion(SuggestionType::kAddressEntry,
                                       u"Hans")}},
      {SuggestionGenerator::SuggestionDataSource::kAutocomplete,
       {test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"name@last.at"),
        test::CreateAutofillSuggestion(SuggestionType::kAutocompleteEntry,
                                       u"Thomas")}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  EXPECT_THAT(external_delegate()->suggestions(),
              ElementsAre(EqualsSuggestion(SuggestionType::kAddressEntry)));
}

// Tests that loyalty card suggestions are merged before the address footer
// (including undo) on Desktop and appended on Android.
TEST_F(BrowserAutofillManagerSuggestionMergingTest,
       AddressAndLoyaltyCard_AutofilledEmailOrLoyaltyField) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});
  autofill_manager().AddSeenForm(form, {EMAIL_OR_LOYALTY_MEMBERSHIP_ID});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      {SuggestionGenerator::SuggestionDataSource::kAddress,
       {Suggestion(u"buddy@gmail.com", SuggestionType::kAddressEntry),
        Suggestion(SuggestionType::kSeparator),
        Suggestion(SuggestionType::kUndo),
        Suggestion(SuggestionType::kManageAddress)}},
      {SuggestionGenerator::SuggestionDataSource::kLoyaltyCard,
       {Suggestion(u"1234", SuggestionType::kLoyaltyCardEntry),
        Suggestion(SuggestionType::kSeparator),
        Suggestion(SuggestionType::kAllLoyaltyCardsEntry),
        Suggestion(SuggestionType::kSeparator),
        Suggestion(SuggestionType::kUndo),
        Suggestion(SuggestionType::kManageLoyaltyCard)}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  const std::vector<Suggestion>& suggestions =
      external_delegate()->suggestions();
#if BUILDFLAG(IS_ANDROID)
  EXPECT_THAT(suggestions,
              SuggestionVectorIdsAre(
                  SuggestionType::kAddressEntry, SuggestionType::kSeparator,
                  SuggestionType::kUndo, SuggestionType::kManageAddress,
                  SuggestionType::kLoyaltyCardEntry));
#else
  EXPECT_THAT(
      suggestions,
      SuggestionVectorIdsAre(
          SuggestionType::kAddressEntry, SuggestionType::kSeparator,
          SuggestionType::kAllLoyaltyCardsEntry, SuggestionType::kSeparator,
          SuggestionType::kUndo, SuggestionType::kManageAddress));
  EXPECT_THAT(suggestions[2].children,
              SuggestionVectorIdsAre(SuggestionType::kLoyaltyCardEntry,
                                     SuggestionType::kSeparator,
                                     SuggestionType::kManageLoyaltyCard));
#endif  // BUILDFLAG(IS_ANDROID)
}

// Tests that loyalty card suggestions containing no top-level entries leave
// email suggestions unmodified.
TEST_F(BrowserAutofillManagerSuggestionMergingTest,
       AddressAndLoyaltyCard_NoAffiliatedLoyaltyCardEntries) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});
  autofill_manager().AddSeenForm(form, {EMAIL_OR_LOYALTY_MEMBERSHIP_ID});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      WithAddressFooter({Suggestion(SuggestionType::kAddressEntry)}),
      {SuggestionGenerator::SuggestionDataSource::kLoyaltyCard,
       {Suggestion(SuggestionType::kAllLoyaltyCardsEntry),
        Suggestion(SuggestionType::kSeparator),
        Suggestion(SuggestionType::kManageLoyaltyCard)}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  EXPECT_THAT(external_delegate()->suggestions(),
              SuggestionVectorIdsAre(SuggestionType::kAddressEntry,
                                     SuggestionType::kSeparator,
                                     SuggestionType::kManageAddress));
}

// Tests that loyalty card suggestions are not merged into address suggestions
// when the trigger field is not an `EMAIL_OR_LOYALTY_MEMBERSHIP_ID` field.
TEST_F(BrowserAutofillManagerSuggestionMergingTest,
       AddressAndLoyaltyCard_NonEmailOrLoyaltyField) {
  const FormData form = test::GetFormData(
      {.fields = {{.label = u"Field",
                   .form_control_type = FormControlType::kInputText}}});
  autofill_manager().AddSeenForm(form, {NAME_FIRST});

  const std::vector<SuggestionGenerator::ReturnedSuggestions> input = {
      WithAddressFooter({Suggestion(SuggestionType::kAddressEntry)}),
      {SuggestionGenerator::SuggestionDataSource::kLoyaltyCard,
       {Suggestion(SuggestionType::kLoyaltyCardEntry),
        Suggestion(SuggestionType::kSeparator),
        Suggestion(SuggestionType::kManageLoyaltyCard)}}};

  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(), input);

  EXPECT_THAT(external_delegate()->suggestions(),
              SuggestionVectorIdsAre(SuggestionType::kAddressEntry,
                                     SuggestionType::kSeparator,
                                     SuggestionType::kManageAddress));
}

// Tests that the `Autofill.SuggestionGeneration.GeneratedFillingProduct` metric
// is correctly emitted for all products that have suggestions generated.
TEST_F(BrowserAutofillManagerTest, GeneratedFillingProductMetric) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAutofillNewSuggestionGeneration);

  base::HistogramTester histogram_tester;

  FormData form = CreateTestAddressFormData();
  test_api(autofill_manager())
      .OnIndividualSuggestionsGenerated(
          form, form.fields()[0],
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          base::TimeTicks::Now(),
          {{SuggestionGenerator::SuggestionDataSource::kAddress,
            {Suggestion(SuggestionType::kAddressEntry)}},
           {SuggestionGenerator::SuggestionDataSource::kPasskey,
            {Suggestion(SuggestionType::kWebauthnCredential)}}});

  histogram_tester.ExpectBucketCount(
      "Autofill.SuggestionGeneration.GeneratedFillingProduct",
      FillingProduct::kAddress, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.SuggestionGeneration.GeneratedFillingProduct",
      FillingProduct::kPasskey, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.SuggestionGeneration.GeneratedFillingProduct", 2);
}

// Tests that custom JS autofill is detected when at least 3 address fields are
// modified.
TEST_F(BrowserAutofillManagerTest,
       OnDidDetectJavaScriptAutofill_AddressPicker_ValidAddressAutofill) {
  FormData form = test::GetFormData({.fields = {{.role = ADDRESS_HOME_LINE1},
                                                {.role = ADDRESS_HOME_CITY},
                                                {.role = ADDRESS_HOME_ZIP}}});
  FormsSeen({form});

  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_EQ(form_structure->field_count(), 3u);
  EXPECT_TRUE(form_structure->field(0)->Type().GetGroups().contains(
      FieldTypeGroup::kAddress));
  EXPECT_TRUE(form_structure->field(1)->Type().GetGroups().contains(
      FieldTypeGroup::kAddress));
  EXPECT_TRUE(form_structure->field(2)->Type().GetGroups().contains(
      FieldTypeGroup::kAddress));

  std::vector<JavaScriptFieldModification> field_modifications = {
      {.field_id = form.fields()[0].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[1].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[2].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[0].global_id(), field_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_TRUE(form_structure->field(0)->did_trigger_javascript_autofill());
  EXPECT_FALSE(form_structure->field(1)->did_trigger_javascript_autofill());
  EXPECT_FALSE(form_structure->field(2)->did_trigger_javascript_autofill());
}

// Tests that custom JS autofill is ignored when fewer than 3 address fields are
// modified and no field underwent prefix completion.
TEST_F(BrowserAutofillManagerTest,
       OnDidDetectJavaScriptAutofill_AddressPicker_InvalidTooFewFields) {
  FormData form = test::GetFormData({.fields = {{.role = ADDRESS_HOME_LINE1},
                                                {.role = ADDRESS_HOME_CITY},
                                                {.role = ADDRESS_HOME_ZIP}}});
  FormsSeen({form});

  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);

  // Only 2 fields in the signal.
  std::vector<JavaScriptFieldModification> field_modifications = {
      {.field_id = form.fields()[0].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[1].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[0].global_id(), field_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_FALSE(form_structure->field(0)->did_trigger_javascript_autofill());
}

// Tests that custom JS autofill is ignored when modified fields belong to
// non-address groups (e.g., credit card fields).
TEST_F(BrowserAutofillManagerTest,
       OnDidDetectJavaScriptAutofill_AddressPicker_InvalidNonAddressFields) {
  // Use credit card fields (FieldTypeGroup::kCreditCard) instead of address.
  FormData form =
      test::GetFormData({.fields = {{.role = CREDIT_CARD_NUMBER},
                                    {.role = CREDIT_CARD_NAME_FULL},
                                    {.role = CREDIT_CARD_EXP_MONTH}}});
  FormsSeen({form});

  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(form_structure->field(0)->Type().GetGroups().contains(
      FieldTypeGroup::kAddress));

  std::vector<JavaScriptFieldModification> field_modifications = {
      {.field_id = form.fields()[0].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[1].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[2].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[0].global_id(), field_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_FALSE(form_structure->field(0)->did_trigger_javascript_autofill());
}

// Tests that an address picker is detected when fewer than 3 address fields
// are modified if the trigger field underwent prefix or substring completion.
TEST_F(
    BrowserAutofillManagerTest,
    OnDidDetectJavaScriptAutofill_AddressPicker_WithCompletionFewerThanMinFields) {
  for (mojom::JavaScriptModificationType completion_type :
       {mojom::JavaScriptModificationType::kPrefixCompletion,
        mojom::JavaScriptModificationType::kSubstringCompletion}) {
    FormData form = test::GetFormData({.fields = {{.role = ADDRESS_HOME_LINE1},
                                                  {.role = ADDRESS_HOME_CITY},
                                                  {.role = ADDRESS_HOME_ZIP}}});
    FormsSeen({form});

    FormStructure* form_structure =
        test_api(autofill_manager()).FindCachedFormById(form.global_id());
    ASSERT_TRUE(form_structure);

    // 2 address fields modified, and the trigger field has `completion_type`.
    std::vector<JavaScriptFieldModification> field_modifications = {
        {.field_id = form.fields()[0].global_id(),
         .modification_type = completion_type},
        {.field_id = form.fields()[1].global_id(),
         .modification_type =
             mojom::JavaScriptModificationType::kReassignment}};

    autofill_manager().OnDidDetectJavaScriptAutofill(
        form, form.fields()[0].global_id(), field_modifications,
        base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

    EXPECT_TRUE(form_structure->field(0)->did_trigger_javascript_autofill());
  }
}

// Tests that a single-field email picker is detected when an email address
// field underwent prefix completion.
TEST_F(BrowserAutofillManagerTest,
       OnDidDetectJavaScriptAutofill_EmailPicker_SingleFieldPrefixCompletion) {
  FormData form = test::GetFormData({.fields = {{.role = EMAIL_ADDRESS}}});
  FormsSeen({form});

  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);

  // Single email field modified with kPrefixCompletion.
  std::vector<JavaScriptFieldModification> field_modifications = {
      {.field_id = form.fields()[0].global_id(),
       .modification_type =
           mojom::JavaScriptModificationType::kPrefixCompletion}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[0].global_id(), field_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_TRUE(form_structure->field(0)->did_trigger_javascript_autofill());
}

// Tests that a single-field email picker is ignored if the modification was not
// a prefix completion.
TEST_F(
    BrowserAutofillManagerTest,
    OnDidDetectJavaScriptAutofill_EmailPicker_InvalidWithoutPrefixCompletion) {
  FormData form = test::GetFormData({.fields = {{.role = EMAIL_ADDRESS}}});
  FormsSeen({form});

  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);

  // Single email field modified with kEmptyToNonEmpty (not kPrefixCompletion).
  std::vector<JavaScriptFieldModification> field_modifications = {
      {.field_id = form.fields()[0].global_id(),
       .modification_type =
           mojom::JavaScriptModificationType::kEmptyToNonEmpty}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[0].global_id(), field_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_FALSE(form_structure->field(0)->did_trigger_javascript_autofill());
}

// Tests that modified fields sharing the same (Type, Value) pair are
// deduplicated, while fields sharing a value with different types (e.g. City
// and State both equal to "New York") are kept distinct.
TEST_F(
    BrowserAutofillManagerTest,
    OnDidDetectJavaScriptAutofill_AddressPicker_DeduplicatesSameTypeAndValue) {
  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1, .value = u"123 Main St"},
                  {.role = ADDRESS_HOME_CITY, .value = u"New York"},
                  {.role = ADDRESS_HOME_STATE, .value = u"New York"},
                  // Mirror state fields with the same type and value.
                  {.role = ADDRESS_HOME_STATE, .value = u"New York"},
                  {.role = ADDRESS_HOME_STATE, .value = u"New York"}}});
  FormsSeen({form});

  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);

  // Case 1: Modifying only the 3 duplicate state fields (all ADDRESS_HOME_STATE
  // with value "New York") should collapse to 1 unique (Type, Value) pair and
  // NOT trigger address picker detection.
  std::vector<JavaScriptFieldModification> duplicate_state_modifications = {
      {.field_id = form.fields()[2].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[3].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[4].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[2].global_id(), duplicate_state_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_FALSE(form_structure->field(2)->did_trigger_javascript_autofill());

  // Case 2: Modifying Street ("123 Main St"), City ("New York"), and State
  // ("New York") should NOT deduplicate City and State despite having the same
  // value, yielding 3 unique (Type, Value) pairs and triggering detection.
  std::vector<JavaScriptFieldModification> valid_modifications = {
      {.field_id = form.fields()[0].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[1].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment},
      {.field_id = form.fields()[2].global_id(),
       .modification_type = mojom::JavaScriptModificationType::kReassignment}};

  autofill_manager().OnDidDetectJavaScriptAutofill(
      form, form.fields()[0].global_id(), valid_modifications,
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());

  EXPECT_TRUE(form_structure->field(0)->did_trigger_javascript_autofill());
}

// Tests that the personalization and trust survey for address autofill is
// not triggered after submitting an address form with less than three fields.
TEST_F(BrowserAutofillManagerTest,
       PersonalizationAndTrust_AddressForm_DoNotTriggerSurvey) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillPersonalizationAndTrustAddressSurvey);

  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1,
                   .autocomplete_attribute = "address-line1"},
                  {.role = ADDRESS_HOME_LINE2,
                   .autocomplete_attribute = "address-line2"}}});

  FormsSeen({form});
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);

  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys)
      .Times(0);

  FormSubmitted(response_data);
}

// Tests that the personalization and trust survey for address autofill is
// triggered after submitting an address form and that the collected PSD is
// correct.
TEST_F(BrowserAutofillManagerTest,
       PersonalizationAndTrust_AddressForm_TriggerSurvey) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillPersonalizationAndTrustAddressSurvey);

  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_FIRST, .autocomplete_attribute = "given-name"},
                  {.role = NAME_LAST, .autocomplete_attribute = "family-name"},
                  {.role = ADDRESS_HOME_LINE1,
                   .autocomplete_attribute = "address-line1"},
                  {.role = ADDRESS_HOME_LINE2,
                   .autocomplete_attribute = "address-line2"}}});

  FormsSeen({form});
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);

  FastForwardBy(base::Milliseconds(42500));

  const HatsSurveyStringData expected_field_filling_stats_data = {
      {"All field types",
       "NAME_FIRST, NAME_LAST, ADDRESS_HOME_LINE1, ADDRESS_HOME_LINE2"},
      {"Total number of fields in form", "4"},
      {"Number of correctly filled fields", "4"},
      {"Number of fields that were submitted empty without filling", "0"},
      {"Number of fields that were modified after filling", "0"},
      {"Number of fields that were cleared after filling", "0"},
      {"Number of fields that were manually filled without filling", "0"},
      {"Filling products used", "Address"},
      {"AutofillAi entity record types used", ""},
      {"AutofillAi entity types used", ""},
      {"BNPL used", "false"},
      {"Time since last Autofill use", "42"},
      {"GIC opt-in accepted", "false"},
      {"Personal Intelligence available", "false"},
      {"Origin of the website (eTLD+1)", "example.test"}};
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     Not(FillingProduct::kAddress), _))
      .Times(0);
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     FillingProduct::kAddress,
                                     Not(expected_field_filling_stats_data)))
      .Times(0);
  EXPECT_CALL(autofill_client(),
              TriggerPersonalizationAndTrustSurveys(
                  FillingProduct::kAddress, expected_field_filling_stats_data));

  FormSubmitted(response_data);
}

// Tests that when both Autofill AI and Address personalization surveys are
// eligible, the Autofill AI survey takes precedence and is triggered instead of
// Address.
TEST_F(BrowserAutofillManagerTest_MockAutofillAi,
       PersonalizationAndTrust_AutofillAiPrecedenceOverAddresses) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillPersonalizationAndTrustAddressSurvey,
       features::kAutofillPersonalizationAndTrustAutofillAiSurvey},
      /*disabled_features=*/{});

  FormData form = test::GetFormData(
      {.fields = {{.role = NAME_LAST, .autocomplete_attribute = "family-name"},
                  {.role = ADDRESS_HOME_LINE1,
                   .autocomplete_attribute = "address-line1"},
                  {.role = ADDRESS_HOME_LINE2,
                   .autocomplete_attribute = "address-line2"},
                  {.role = EMAIL_ADDRESS, .autocomplete_attribute = "email"},
                  {.autocomplete_attribute = "passport-number"}}});

  FormsSeen({form});
  FormStructure* form_structure =
      test_api(autofill_manager()).FindCachedFormById(form.global_id());
  ASSERT_TRUE(form_structure);
  form_structure->field(4)->SetTypeTo(AutofillType(PASSPORT_NUMBER),
                                      std::nullopt);

  // Fill address fields from a non-AI-fillable field so `NAME_LAST` remains
  // blocked by Autofill AI and can be tested as manually filled below.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[1], kElvisProfileGuid);

  const HatsSurveyStringData expected_first_survey_data = {
      {"All field types",
       "NAME_LAST, EMAIL_ADDRESS, ADDRESS_HOME_LINE1, ADDRESS_HOME_LINE2, "
       "PASSPORT_NUMBER"},
      {"Total number of fields in form", "5"},
      {"Number of correctly filled fields", "3"},
      {"Number of fields that were submitted empty without filling", "2"},
      {"Number of fields that were modified after filling", "0"},
      {"Number of fields that were cleared after filling", "0"},
      {"Number of fields that were manually filled without filling", "0"},
      {"Filling products used", "Address"},
      {"AutofillAi entity record types used", ""},
      {"AutofillAi entity types used", ""},
      {"BNPL used", "false"},
      {"Time since last Autofill use", "0"},
      {"GIC opt-in accepted", "false"},
      {"Personal Intelligence available", "false"},
      {"Origin of the website (eTLD+1)", "example.test"}};

  // AutofillAi was not used, should trigger Address survey.
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     Not(FillingProduct::kAddress), _))
      .Times(0);
  EXPECT_CALL(autofill_client(),
              TriggerPersonalizationAndTrustSurveys(
                  FillingProduct::kAddress, Not(expected_first_survey_data)))
      .Times(0);
  EXPECT_CALL(autofill_client(),
              TriggerPersonalizationAndTrustSurveys(
                  FillingProduct::kAddress, expected_first_survey_data));

  FormSubmitted(response_data);

  Mock::VerifyAndClearExpectations(&autofill_client());

  ON_CALL(autofill_client(), IsGlicConsented).WillByDefault(Return(true));
  NiceMock<personal_context::MockPersonalContextEligibilityService>
      mock_eligibility_service;
  ON_CALL(mock_eligibility_service, GetEligibilityState)
      .WillByDefault(
          Return(personal_context::PersonalContextEligibilityState::kEligible));
  autofill_client().set_personal_context_eligibility_service(
      &mock_eligibility_service);

  // Fill the Autofill AI field.
  autofill_manager().FillOrPreviewField(
      mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
      form.global_id(), form.fields()[4].global_id(), u"12345678",
      FillingProduct::kAutofillAi, PASSPORT_NUMBER);
  test_api(response_data).fields()[4].set_value(u"12345678");

  // Record Autofill AI interaction for the 5th field.
  EntityInstance entity = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});
  test_api(*autofill_client().GetAutofillAiManager())
      .user_suggestion_interactions()
      .SuggestionsShown(*form_structure, *form_structure->field(4));
  test_api(*autofill_client().GetAutofillAiManager())
      .user_suggestion_interactions()
      .SuggestionAccepted(*form_structure, {form_structure->field(4)}, entity);

  test_api(response_data).fields()[0].set_value(u"new value");
  form_structure->field(0)->AddFieldModifier(FieldModifier::kUser);
  test_api(response_data).fields()[1].set_value(u"another value");
  form_structure->field(1)->AddFieldModifier(FieldModifier::kUser);
  test_api(response_data).fields()[2].set_value(u"");
  form_structure->field(2)->AddFieldModifier(FieldModifier::kUser);

  const HatsSurveyStringData expected_second_survey_data = {
      {"All field types",
       "NAME_LAST, EMAIL_ADDRESS, ADDRESS_HOME_LINE1, ADDRESS_HOME_LINE2, "
       "PASSPORT_NUMBER"},
      {"Total number of fields in form", "5"},
      {"Number of correctly filled fields", "2"},
      {"Number of fields that were submitted empty without filling", "0"},
      {"Number of fields that were modified after filling", "1"},
      {"Number of fields that were cleared after filling", "1"},
      {"Number of fields that were manually filled without filling", "1"},
      {"Filling products used", "Address, AutofillAi"},
      {"AutofillAi entity record types used", "PersonalContext"},
      {"AutofillAi entity types used", "Passport"},
      {"BNPL used", "false"},
      {"Time since last Autofill use", "0"},
      {"GIC opt-in accepted", "true"},
      {"Personal Intelligence available", "true"},
      {"Origin of the website (eTLD+1)", "example.test"}};
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     Not(FillingProduct::kAutofillAi), _))
      .Times(0);
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     FillingProduct::kAutofillAi,
                                     Not(expected_second_survey_data)))
      .Times(0);
  EXPECT_CALL(autofill_client(),
              TriggerPersonalizationAndTrustSurveys(
                  FillingProduct::kAutofillAi, expected_second_survey_data));

  FormSubmitted(response_data);
  autofill_client().set_personal_context_eligibility_service(nullptr);
}

// Tests that the personalization survey is triggered when a credit card form is
// submitted and the survey conditions are met.
TEST_F(BrowserAutofillManagerTest, PersonalizationAndTrust_CreditCard) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillPersonalizationAndTrustCreditCardSurvey);

  const FormData form =
      test::GetFormData({.fields = {{.role = CREDIT_CARD_NAME_FULL,
                                     .autocomplete_attribute = "cc-name"},
                                    {.role = CREDIT_CARD_NUMBER,
                                     .autocomplete_attribute = "cc-number"}}});

  FormsSeen({form});
  const FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], MakeGuid(4));

  const HatsSurveyStringData expected_field_filling_stats_data = {
      {"All field types", "CREDIT_CARD_NAME_FULL, CREDIT_CARD_NUMBER"},
      {"Total number of fields in form", "2"},
      {"Number of correctly filled fields", "2"},
      {"Number of fields that were submitted empty without filling", "0"},
      {"Number of fields that were modified after filling", "0"},
      {"Number of fields that were cleared after filling", "0"},
      {"Number of fields that were manually filled without filling", "0"},
      {"Filling products used", "CreditCard"},
      {"AutofillAi entity record types used", ""},
      {"AutofillAi entity types used", ""},
      {"BNPL used", "false"},
      {"Time since last Autofill use", "0"},
      {"GIC opt-in accepted", "false"},
      {"Personal Intelligence available", "false"},
      {"Origin of the website (eTLD+1)", "example.test"}};
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     Not(FillingProduct::kCreditCard), _))
      .Times(0);
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     FillingProduct::kCreditCard,
                                     Not(expected_field_filling_stats_data)))
      .Times(0);
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     FillingProduct::kCreditCard,
                                     expected_field_filling_stats_data));

  FormSubmitted(response_data);
}

// Tests that the personalization survey records when a credit card form was
// filled using a BNPL virtual card.
TEST_F(BrowserAutofillManagerTest, PersonalizationAndTrust_CreditCard_Bnpl) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillPersonalizationAndTrustCreditCardSurvey);

  CreditCard bnpl_card = test::GetCreditCard();
  bnpl_card.set_issuer_id(
      ConvertToBnplIssuerIdString(BnplIssuer::IssuerId::kBnplAffirm));
  bnpl_card.set_is_bnpl_card(true);
  personal_data().payments_data_manager().AddCreditCard(bnpl_card);

  const FormData form =
      test::GetFormData({.fields = {{.role = CREDIT_CARD_NAME_FULL,
                                     .autocomplete_attribute = "cc-name"},
                                    {.role = CREDIT_CARD_NUMBER,
                                     .autocomplete_attribute = "cc-number"}}});

  FormsSeen({form});
  const FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], bnpl_card.guid());

  const HatsSurveyStringData expected_field_filling_stats_data = {
      {"All field types", "CREDIT_CARD_NAME_FULL, CREDIT_CARD_NUMBER"},
      {"Total number of fields in form", "2"},
      {"Number of correctly filled fields", "2"},
      {"Number of fields that were submitted empty without filling", "0"},
      {"Number of fields that were modified after filling", "0"},
      {"Number of fields that were cleared after filling", "0"},
      {"Number of fields that were manually filled without filling", "0"},
      {"Filling products used", "CreditCard"},
      {"AutofillAi entity record types used", ""},
      {"AutofillAi entity types used", ""},
      {"BNPL used", "true"},
      {"Time since last Autofill use", "0"},
      {"GIC opt-in accepted", "false"},
      {"Personal Intelligence available", "false"},
      {"Origin of the website (eTLD+1)", "example.test"}};
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     Not(FillingProduct::kCreditCard), _))
      .Times(0);
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     FillingProduct::kCreditCard,
                                     Not(expected_field_filling_stats_data)))
      .Times(0);
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     FillingProduct::kCreditCard,
                                     expected_field_filling_stats_data));

  FormSubmitted(response_data);
}

// Tests that when both One-Time Password (OTP) and Address personalization
// surveys are eligible, the OTP survey takes precedence and is triggered
// instead of Address.
TEST_F(BrowserAutofillManagerTest,
       PersonalizationAndTrust_OtpPrecedenceOverAddresses) {
  base::test::ScopedFeatureList feature_list(
      {features::kAutofillPersonalizationAndTrustAddressSurvey,
       features::kAutofillPersonalizationAndTrustOneTimePasswordFilledSurvey});

  FormData form = test::GetFormData(
      {.fields = {{.role = ADDRESS_HOME_LINE1,
                   .autocomplete_attribute = "address-line1"},
                  {.role = ADDRESS_HOME_LINE2,
                   .autocomplete_attribute = "address-line2"},
                  {.role = EMAIL_ADDRESS, .autocomplete_attribute = "email"},
                  {.role = ONE_TIME_CODE,
                   .autocomplete_attribute = "one-time-code"}}});

  FormsSeen({form});

  // Fill address fields.
  FormData response_data =
      AutofillFormAndGetResults(form, form.fields()[0], kElvisProfileGuid);

  // Fill the OTP field.
  autofill_manager().FillOrPreviewField(
      mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
      form.global_id(), form.fields()[3].global_id(), u"123456",
      FillingProduct::kOneTimePassword, ONE_TIME_CODE);
  test_api(response_data).fields()[3].set_value(u"123456");

  const HatsSurveyStringData expected_survey_data = {
      {"All field types",
       "EMAIL_ADDRESS, ADDRESS_HOME_LINE1, ADDRESS_HOME_LINE2, "
       "ONE_TIME_CODE"},
      {"Total number of fields in form", "4"},
      {"Number of correctly filled fields", "4"},
      {"Number of fields that were submitted empty without filling", "0"},
      {"Number of fields that were modified after filling", "0"},
      {"Number of fields that were cleared after filling", "0"},
      {"Number of fields that were manually filled without filling", "0"},
      {"Filling products used", "Address, OneTimePassword"},
      {"AutofillAi entity record types used", ""},
      {"AutofillAi entity types used", ""},
      {"BNPL used", "false"},
      {"Time since last Autofill use", "0"},
      {"GIC opt-in accepted", "false"},
      {"Personal Intelligence available", "false"},
      {"Origin of the website (eTLD+1)", "example.test"}};

  // OTP was used and should take precedence over Address.
  EXPECT_CALL(autofill_client(), TriggerPersonalizationAndTrustSurveys(
                                     Not(FillingProduct::kOneTimePassword), _))
      .Times(0);
  EXPECT_CALL(autofill_client(),
              TriggerPersonalizationAndTrustSurveys(
                  FillingProduct::kOneTimePassword, Not(expected_survey_data)))
      .Times(0);
  EXPECT_CALL(autofill_client(),
              TriggerPersonalizationAndTrustSurveys(
                  FillingProduct::kOneTimePassword, expected_survey_data));

  FormSubmitted(response_data);
}

class BrowserAutofillManagerIbanSuggestionGenerationTest
    : public BrowserAutofillManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserAutofillManagerIbanSuggestionGenerationTest() {
    feature_list_.InitWithFeatureState(
        features::kAutofillNewSuggestionGeneration, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserAutofillManagerIbanSuggestionGenerationTest,
                         testing::Bool());

// Tests that IBAN suggestions are only generated when the client provides
// `IbanManager`, and that unsupported clients (such as iOS) do not generate
// IBAN suggestions even when server IBANs are synced.
TEST_P(BrowserAutofillManagerIbanSuggestionGenerationTest,
       DoesNotGenerateIbanSuggestionsWithoutIbanManager) {
  personal_data().test_payments_data_manager().AddServerIban(
      test::GetServerIban());
  ON_CALL(iban_manager(), OnGetSingleFieldSuggestions)
      .WillByDefault(
          [this](const FormStructure& form, const FormFieldData& field,
                 const AutofillField& autofill_field, AutofillClient& client,
                 SingleFieldFillRouter::OnSuggestionsReturnedCallback&
                     on_suggestions_returned) {
            return iban_manager().IbanManager::OnGetSingleFieldSuggestions(
                form, field, autofill_field, client, on_suggestions_returned);
          });
  ON_CALL(autocomplete_history_manager(), OnGetSingleFieldSuggestions)
      .WillByDefault(
          [](const FormData& form, const FormStructure* form_structure,
             const FormFieldData& field, const AutofillField* autofill_field,
             const AutofillClient& client,
             SingleFieldFillRouter::OnSuggestionsReturnedCallback
                 on_suggestions_returned) {
            std::move(on_suggestions_returned).Run(field.global_id(), {});
          });

  FormData form = CreateTestIbanFormData(/*value=*/"");
  FormsSeen({form});

  auto& mock_payments_client =
      static_cast<MockPaymentsAutofillClient&>(payments_autofill_client());

  // When `IbanManager` is present, IBAN suggestions are generated.
  OnAskForValuesToFill(form, form.fields()[0]);
  EXPECT_THAT(external_delegate()->suggestions(),
              Contains(Field(&Suggestion::type, SuggestionType::kIbanEntry)));

  // When `IbanManager` is null (e.g. on iOS), IBAN suggestions are not
  // generated and blocklist metrics are not logged.
  base::HistogramTester histogram_tester;
  ON_CALL(mock_payments_client, GetIbanManager).WillByDefault(Return(nullptr));
  OnAskForValuesToFill(form, form.fields()[0]);
  EXPECT_THAT(external_delegate()->suggestions(), IsEmpty());
  histogram_tester.ExpectTotalCount("Autofill.Iban.SuggestionsBlockListStatus",
                                    0);
}

}  // namespace
}  // namespace autofill
