// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_logger.h"

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "components/autofill/core/browser/autofill_ai_form_rationalization.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/personal_context_entity_metadata_manager.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_processing/autofill_ai/determine_attribute_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_ukm_logger.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/permissions/autofill_ai/autofill_ai_permission_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/metrics/profile_metrics_service.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {

namespace {

void LogFunnelMetric(std::string_view funnel_metric_name,
                     std::optional<EntityType> entity_type,
                     std::optional<EntityInstance::RecordType> record_type,
                     bool submission_state,
                     bool metric_value) {
  // Only entity-type-specific histograms are split by record type.
  CHECK(!record_type || entity_type);

  static constexpr std::string_view kFunnelHistogramMask =
      "Autofill.Ai.Funnel.%s.%s%s%s";

  const std::string entity_type_str =
      entity_type ? base::StrCat({".", EntityTypeToMetricsString(*entity_type)})
                  : "";
  const std::string record_type_str =
      record_type
          ? base::StrCat({".", EntityRecordTypeToMetricsString(*record_type)})
          : "";

  // Emit both the `Aggregate` variant of the metric and the one corresponding
  // to the `submission_state`.
  for (std::string_view submission_state_str :
       {(submission_state ? "Submitted" : "Abandoned"), "Aggregate"}) {
    base::UmaHistogramBoolean(
        base::StringPrintf(kFunnelHistogramMask, submission_state_str,
                           funnel_metric_name, entity_type_str,
                           record_type_str),
        metric_value);
  }
}

void LogKeyMetric(std::string_view key_metric_name,
                  std::optional<EntityType> entity_type,
                  std::optional<EntityInstance::RecordType> record_type,
                  bool metric_value,
                  metrics::ProfileMetricsService& profile_metrics_service,
                  std::string_view suffix = "") {
  static constexpr std::string_view kKeyMetricsHistogramMask =
      "Autofill.Ai.KeyMetrics.%s%s%s%s";

  const std::string entity_type_str =
      entity_type ? base::StrCat({".", EntityTypeToMetricsString(*entity_type)})
                  : "";
  const std::string record_type_str =
      record_type
          ? base::StrCat({".", EntityRecordTypeToMetricsString(*record_type)})
          : "";

  profile_metrics_service.UmaHistogramBoolean(
      base::StringPrintf(kKeyMetricsHistogramMask, key_metric_name,
                         entity_type_str, record_type_str, suffix),
      metric_value);
}

bool IsMergeConstraintField(EntityType entity_type,
                            const AutofillField& field) {
  const FieldType ai_type = field.Type().GetAutofillAiType(entity_type);
  return std::ranges::any_of(
      entity_type.merge_constraints(),
      [&](const DenseSet<AttributeType>& constraint_set) {
        return std::ranges::any_of(
            constraint_set, [&](AttributeType attr_type) {
              return attr_type.field_subtypes().contains(ai_type);
            });
      });
}

}  // namespace

AutofillAiLogger::AutofillAiLogger(AutofillClient* client)
    : client_(CHECK_DEREF(client)),
      ukm_logger_(client),
      profile_metrics_service_(CHECK_DEREF(client->GetProfileMetricsService())),
      entity_metadata_manager_(
          client->GetPersonalContextEntityMetadataManager()) {}
AutofillAiLogger::~AutofillAiLogger() {
  for (const auto& [form_id, states] : form_states_) {
    if (!submitted_forms_.contains(form_id)) {
      RecordFunnelMetrics(states, /*submission_state=*/false);
    }
  }
  for (const auto& [form_id, entities] : personal_context_entities_shown_) {
    if (!submitted_forms_.contains(form_id)) {
      RecordPersonalContextSuppressionMetrics(form_id);
    }
  }
}

void AutofillAiLogger::OnFormHasDataToFill(
    FormGlobalId form_id,
    DenseSet<EntityType> form_relevant_entity_types,
    base::span<const EntityInstance> stored_entities) {
  const url::Origin main_frame_origin =
      client_->GetLastCommittedPrimaryMainFrameOrigin();
  std::map<EntityInstance::RecordType, DenseSet<EntityType>>
      entity_types_by_record_type;
  std::map<EntityInstance::RecordType, DenseSet<EntityType>>
      affiliated_entity_types_by_record_type;
  for (const EntityInstance& entity : stored_entities) {
    entity_types_by_record_type[entity.record_type()].insert(entity.type());
    if (entity.IsAffiliatedWithOrigin(main_frame_origin)) {
      affiliated_entity_types_by_record_type[entity.record_type()].insert(
          entity.type());
    }
  }
  for (EntityType entity_type : form_relevant_entity_types) {
    for (EntityInstance::RecordType record_type :
         DenseSet<EntityInstance::RecordType>::all()) {
      form_states_[form_id][entity_type][record_type].has_data_to_fill =
          entity_types_by_record_type[record_type].contains(entity_type);
      const bool has_domain_attribute = std::visit(
          absl::Overload{
              [](const EntityType::AllHostnamesVisibility&) { return false; },
              [](const EntityType::SameEtldPlusOneVisibility&) {
                return true;
              }},
          entity_type.suggestion_visibility());
      if (has_domain_attribute) {
        affiliated_form_states_[form_id][entity_type][record_type]
            .has_data_to_fill =
            affiliated_entity_types_by_record_type[record_type].contains(
                entity_type);
      }
    }
  }
}

void AutofillAiLogger::OnSuggestionsShown(
    const FormStructure& form,
    const AutofillField& field,
    base::span<const EntityInstance* const> entities_suggested,
    ukm::SourceId ukm_source_id) {
  auto suggested_entity_types =
      base::MakeFlatSet<std::pair<EntityType, EntityInstance::RecordType>>(
          entities_suggested, /*comp=*/{},
          [](const EntityInstance* const entity) {
            return std::pair(entity->type(), entity->record_type());
          });
  for (const auto& [entity_type, record_type] : suggested_entity_types) {
    form_states_[form.global_id()][entity_type][record_type].suggestions_shown =
        true;
    ukm_logger_.LogFieldEvent(ukm_source_id, form, field, entity_type,
                              record_type,
                              AutofillAiUkmLogger::EventType::kSuggestionShown);
  }
  const url::Origin main_frame_origin =
      client_->GetLastCommittedPrimaryMainFrameOrigin();
  for (const EntityInstance* const entity : entities_suggested) {
    if (entity->IsAffiliatedWithOrigin(main_frame_origin)) {
      affiliated_form_states_[form.global_id()][entity->type()]
                             [entity->record_type()]
                                 .suggestions_shown = true;
    }
    if (entity->record_type() == EntityInstance::RecordType::kPersonalContext) {
      personal_context_entities_shown_[form.global_id()].insert(*entity);
    }
  }
}

void AutofillAiLogger::OnDidFillSuggestion(const FormStructure& form,
                                           const AutofillField& field,
                                           const EntityInstance& entity_filled,
                                           ukm::SourceId ukm_source_id) {
  form_states_[form.global_id()][entity_filled.type()]
              [entity_filled.record_type()]
                  .did_fill_suggestions = true;
  if (entity_filled.IsAffiliatedWithOrigin(
          client_->GetLastCommittedPrimaryMainFrameOrigin())) {
    affiliated_form_states_[form.global_id()][entity_filled.type()]
                           [entity_filled.record_type()]
                               .did_fill_suggestions = true;
  }
  ukm_logger_.LogFieldEvent(ukm_source_id, form, field, entity_filled.type(),
                            entity_filled.record_type(),
                            AutofillAiUkmLogger::EventType::kSuggestionFilled);
}

void AutofillAiLogger::OnEditedAutofilledField(const FormStructure& form,
                                               const AutofillField& field,
                                               ukm::SourceId ukm_source_id) {
  const FilledEntityInfo* last_filled_entity =
      base::FindOrNull(last_filled_entity_, field.global_id());
  if (!last_filled_entity) {
    return;
  }
  const auto& [entity_type, entity_record_type, is_affiliated] =
      *last_filled_entity;
  FunnelState& state =
      form_states_[form.global_id()][entity_type][entity_record_type];
  state.edited_autofilled_field = true;
  if (IsMergeConstraintField(entity_type, field)) {
    state.edited_merge_constraint_field = true;
  }
  if (is_affiliated) {
    affiliated_form_states_[form.global_id()][entity_type][entity_record_type]
        .edited_autofilled_field = true;
  }
  ukm_logger_.LogFieldEvent(
      ukm_source_id, form, field, entity_type, entity_record_type,
      AutofillAiUkmLogger::EventType::kEditedAutofilledValue);
}

void AutofillAiLogger::OnDidFillField(const FormStructure& form,
                                      const AutofillField& field,
                                      const EntityInstance& entity_filled,
                                      ukm::SourceId ukm_source_id) {
  last_filled_entity_.insert_or_assign(
      field.global_id(),
      FilledEntityInfo{.entity_type = entity_filled.type(),
                       .record_type = entity_filled.record_type(),
                       .is_affiliated = entity_filled.IsAffiliatedWithOrigin(
                           client_->GetLastCommittedPrimaryMainFrameOrigin())});
  ukm_logger_.LogFieldEvent(ukm_source_id, form, field, entity_filled.type(),
                            entity_filled.record_type(),
                            AutofillAiUkmLogger::EventType::kFieldFilled);
}

void AutofillAiLogger::OnImportPromptResult(
    const FormData& form,
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityType entity_type,
    EntityInstance::RecordType record_type,
    AutofillClient::AutofillAiBubbleResult result,
    ukm::SourceId ukm_source_id) {
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.",
                    EntityPromptTypeToMetricsString(prompt_type), ".",
                    EntityTypeToMetricsString(entity_type), ".",
                    EntityRecordTypeToMetricsString(record_type)}),
      result);
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.",
                    EntityPromptTypeToMetricsString(prompt_type), ".",
                    EntityTypeToMetricsString(entity_type)}),
      result);
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.Ai.",
                    EntityPromptTypeToMetricsString(prompt_type),
                    ".AllEntities"}),
      result);
  ukm_logger_.LogImportPromptResult(form, prompt_type, entity_type, record_type,
                                    result, ukm_source_id);
}

void AutofillAiLogger::RecordFormMetrics(const FormStructure& form,
                                         ukm::SourceId ukm_source_id,
                                         bool submission_state,
                                         bool opt_in_status) {
  if (submission_state) {
    submitted_forms_.insert(form.global_id());
  }
  std::map<EntityType, std::map<EntityInstance::RecordType, FunnelState>>
      funnel_states = form_states_[form.global_id()];
  if (funnel_states.empty()) {
    return;
  }
  if (submission_state) {
    using enum AutofillAiOptInStatus;
    base::UmaHistogramEnumeration("Autofill.Ai.OptIn.Status.Submission",
                                  opt_in_status ? kOptedIn : kOptedOut);

    for (const auto& [entity_type, states] : funnel_states) {
      FunnelState combined_state = CombineStates(states);
      ukm_logger_.LogKeyMetrics(
          ukm_source_id, form, entity_type, combined_state.has_data_to_fill,
          combined_state.suggestions_shown, combined_state.did_fill_suggestions,
          combined_state.edited_autofilled_field, opt_in_status);
    }
    if (opt_in_status || IsAutofillAiDefaultAvailabilityEnabled()) {
      RecordKeyMetrics(funnel_states);
      RecordAffiliatedKeyMetrics(affiliated_form_states_[form.global_id()]);
    }
  }
  RecordFunnelMetrics(funnel_states, submission_state);
  RecordPersonalContextSuppressionMetrics(form.global_id());
  RecordNumberOfFieldsFilled(form, funnel_states, opt_in_status);
}

void AutofillAiLogger::RecordFunnelMetrics(
    const FormFunnelStateMap& funnel_states,
    bool submission_state) const {
  std::map<EntityType, FunnelState> record_type_agnostic_states;
  // `funnel_states` is a map of EntityType -> RecordType -> FunnelState.
  // Compress the RecordType dimension into an EntityType -> FunnelState map.
  for (const auto& [type, states] : funnel_states) {
    record_type_agnostic_states.insert({type, CombineStates(states)});
  }
  FunnelState combined_state = CombineStates(record_type_agnostic_states);

  RecordFunnelMetricsForState(combined_state, /*entity_type=*/std::nullopt,
                              /*record_type=*/std::nullopt, submission_state);

  for (const auto& [entity_type, states] : funnel_states) {
    base::UmaHistogramEnumeration(
        base::StrCat({"Autofill.Ai.Funnel.",
                      submission_state ? "Submitted" : "Abandoned",
                      ".Eligibility2"}),
        entity_type.name());
    base::UmaHistogramEnumeration("Autofill.Ai.Funnel.Aggregate.Eligibility2",
                                  entity_type.name());

    RecordFunnelMetricsForState(record_type_agnostic_states[entity_type],
                                entity_type,
                                /*record_type=*/std::nullopt, submission_state);
    for (const auto& [record_type, state] : states) {
      RecordFunnelMetricsForState(state, entity_type, record_type,
                                  submission_state);
    }
  }
}

void AutofillAiLogger::RecordFunnelMetricsForState(
    FunnelState funnel_state,
    std::optional<EntityType> entity_type,
    std::optional<EntityInstance::RecordType> record_type,
    bool submission_state) const {
  LogFunnelMetric("ReadinessAfterEligibility", entity_type, record_type,
                  submission_state, funnel_state.has_data_to_fill);
  if (!funnel_state.has_data_to_fill) {
    return;
  }
  LogFunnelMetric("SuggestionAfterReadiness", entity_type, record_type,
                  submission_state, funnel_state.suggestions_shown);
  if (!funnel_state.suggestions_shown) {
    return;
  }
  LogFunnelMetric("FillAfterSuggestion", entity_type, record_type,
                  submission_state, funnel_state.did_fill_suggestions);
  if (!funnel_state.did_fill_suggestions) {
    return;
  }
  LogFunnelMetric("CorrectionAfterFill", entity_type, record_type,
                  submission_state, funnel_state.edited_autofilled_field);
}

void AutofillAiLogger::RecordKeyMetrics(
    const FormFunnelStateMap& funnel_states) const {
  std::map<EntityType, FunnelState> record_type_agnostic_states;
  std::map<EntityInstance::RecordType, FunnelState> entity_type_agnostic_states;
  // `funnel_states` is a map of `EntityType` -> `RecordType` -> `FunnelState`.
  // Compress the RecordType dimension into an `EntityType` -> `FunnelState` map
  // and the EntityType dimension into a `RecordType` -> `FunnelState` map.
  for (const auto& [type, states] : funnel_states) {
    record_type_agnostic_states.insert({type, CombineStates(states)});
    for (const auto& [record_type, state] : states) {
      entity_type_agnostic_states[record_type] = CombineStates(
          std::array{entity_type_agnostic_states[record_type], state});
    }
  }
  FunnelState combined_state = CombineStates(record_type_agnostic_states);
  RecordKeyMetricsForState(combined_state, /*entity_type=*/std::nullopt,
                           /*record_type=*/std::nullopt);
  RecordFillingAcceptanceBySuggestionMix(/*entity_type=*/std::nullopt,
                                         entity_type_agnostic_states);
  for (const auto& [record_type, state] : entity_type_agnostic_states) {
    RecordKeyMetricsForState(state, /*entity_type=*/std::nullopt, record_type);
  }
  for (const auto& [entity_type, state] : record_type_agnostic_states) {
    RecordKeyMetricsForState(state, entity_type, /*record_type=*/std::nullopt);
  }
  for (const auto& [entity_type, states] : funnel_states) {
    for (const auto& [record_type, state] : states) {
      RecordKeyMetricsForState(state, entity_type, record_type);
    }
    RecordFillingAcceptanceBySuggestionMix(entity_type, states);
  }
}

void AutofillAiLogger::RecordFillingAcceptanceBySuggestionMix(
    std::optional<EntityType> entity_type,
    const std::map<EntityInstance::RecordType, FunnelState>& funnel_states)
    const {
  const auto shown_record_types_count = std::ranges::count_if(
      funnel_states, &FunnelState::suggestions_shown,
      &std::pair<const EntityInstance::RecordType, FunnelState>::second);
  const std::string_view suggestion_mix_suffix =
      shown_record_types_count > 1 ? ".Mixed" : ".Only";
  for (const auto& [record_type, state] : funnel_states) {
    if (state.suggestions_shown) {
      LogKeyMetric("FillingAcceptance", entity_type, record_type,
                   state.did_fill_suggestions, *profile_metrics_service_,
                   suggestion_mix_suffix);
    }
  }
}

void AutofillAiLogger::RecordKeyMetricsForState(
    FunnelState funnel_state,
    std::optional<EntityType> entity_type,
    std::optional<EntityInstance::RecordType> record_type,
    std::string_view suffix) const {
  LogKeyMetric("FillingReadiness", entity_type, record_type,
               funnel_state.has_data_to_fill, *profile_metrics_service_,
               suffix);
  LogKeyMetric("FillingAssistance", entity_type, record_type,
               funnel_state.did_fill_suggestions, *profile_metrics_service_,
               suffix);
  if (funnel_state.suggestions_shown) {
    LogKeyMetric("FillingAcceptance", entity_type, record_type,
                 funnel_state.did_fill_suggestions, *profile_metrics_service_,
                 suffix);
  }
  if (funnel_state.did_fill_suggestions) {
    LogKeyMetric("FillingCorrectness", entity_type, record_type,
                 !funnel_state.edited_autofilled_field,
                 *profile_metrics_service_, suffix);
    if (suffix.empty() &&
        record_type == EntityInstance::RecordType::kPersonalContext) {
      LogPersonalContextFillingCorrectnessMergeConstraints(
          entity_type, !funnel_state.edited_merge_constraint_field);
    }
  }
}

void AutofillAiLogger::RecordAffiliatedKeyMetrics(
    const FormFunnelStateMap& funnel_states) const {
  for (const auto& [entity_type, states] : funnel_states) {
    RecordKeyMetricsForState(CombineStates(states), entity_type,
                             /*record_type=*/std::nullopt,
                             /*suffix=*/".Affiliated");
    for (const auto& [record_type, state] : states) {
      RecordKeyMetricsForState(state, entity_type, record_type,
                               /*suffix=*/".Affiliated");
    }
  }
}

void AutofillAiLogger::RecordPersonalContextSuppressionMetrics(
    FormGlobalId form_id) const {
  const base::flat_set<EntityInstance, EntityInstance::CompareByGuid>*
      entities = base::FindOrNull(personal_context_entities_shown_, form_id);
  if (!entities || !entity_metadata_manager_) {
    return;
  }
  for (const EntityInstance& entity : *entities) {
    const bool is_suppressed = entity_metadata_manager_->IsSuppressed(entity);
    profile_metrics_service_->UmaHistogramBoolean(
        base::StrCat({"Autofill.Ai.Suppression.",
                      EntityTypeToMetricsString(entity.type()),
                      ".PersonalContext"}),
        is_suppressed);
    profile_metrics_service_->UmaHistogramBoolean(
        "Autofill.Ai.Suppression.PersonalContext", is_suppressed);
  }
}

void AutofillAiLogger::RecordNumberOfFieldsFilled(
    const FormStructure& form,
    const FormFunnelStateMap& funnel_states,
    bool opt_in_status) const {
  const int num_filled_fields = std::ranges::count_if(
      form, [&](const std::unique_ptr<AutofillField>& field) {
        switch (field->filling_product()) {
          case FillingProduct::kAddress:
          case FillingProduct::kCreditCard:
          case FillingProduct::kMerchantPromoCode:
          case FillingProduct::kIban:
          case FillingProduct::kPassword:
          case FillingProduct::kAutofillAi:
          case FillingProduct::kLoyaltyCard:
          case FillingProduct::kIdentityCredential:
          case FillingProduct::kOneTimePassword:
            return true;
          case FillingProduct::kAutocomplete:
          case FillingProduct::kCompose:
          case FillingProduct::kDataList:
          case FillingProduct::kPasskey:
          case FillingProduct::kNone:
            return false;
        }
      });
  const bool has_data_to_fill =
      std::ranges::any_of(funnel_states, [&](const auto& type_and_states) {
        const auto& [type, states] = type_and_states;
        return CombineStates(states).has_data_to_fill;
      });
  const int num_autofill_ai_filled_fields = std::ranges::count(
      form, FillingProduct::kAutofillAi, &AutofillField::filling_product);
  const std::string total_opt_in_histogram_name =
      base::StrCat({"Autofill.Ai.NumberOfFilledFields.Total.",
                    opt_in_status ? "OptedIn" : "OptedOut"});
  const std::string total_readiness_histogram_name =
      base::StrCat({"Autofill.Ai.NumberOfFilledFields.Total.",
                    has_data_to_fill ? "HasDataToFill" : "NoDataToFill"});
  base::UmaHistogramCounts100(total_opt_in_histogram_name, num_filled_fields);
  base::UmaHistogramCounts100(total_readiness_histogram_name,
                              num_filled_fields);

  if (opt_in_status) {
    base::UmaHistogramCounts100(
        "Autofill.Ai.NumberOfFilledFields.AutofillAi.OptedIn",
        num_autofill_ai_filled_fields);
  }
  if (has_data_to_fill) {
    base::UmaHistogramCounts100(
        "Autofill.Ai.NumberOfFilledFields.AutofillAi.HasDataToFill",
        num_autofill_ai_filled_fields);
  }
}

}  // namespace autofill
