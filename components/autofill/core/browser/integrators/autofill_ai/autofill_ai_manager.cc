// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "components/autofill/core/browser/autofill_ai_form_rationalization.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/form_processing/autofill_ai/determine_attribute_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_driver_factory.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_logger.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/browser/permissions/autofill_ai/autofill_ai_permission_util.h"
#include "components/autofill/core/browser/studies/hats_surveys_util.h"
#include "components/autofill/core/browser/suggestions/autofill_ai/autofill_ai_suggestion_generator.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_generator.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace autofill {

namespace {

void PrefetchAmbientAutofillContext(AutofillClient& client,
                                    AutofillManager& manager) {
  DenseSet<EntityType> types;
  manager.ForEachCachedForm([&](const FormStructure& form) {
    types.insert_all(GetRelevantEntityTypesForFields(form.fields()));
  });

  // Filter for allowed types in a separate pass to avoid redundant
  // `MayPerformAutofillAiAction` calls.
  for (EntityType type : types) {
    if (!MayPerformAutofillAiAction(
            client, AutofillAiAction::kTypeSupportsAmbientAutofillData, type)) {
      types.erase(type);
    }
  }

  if (types.empty()) {
    return;
  }

  if (AutofillAiPersonalContextAccessManager* access_manager =
          client.GetAutofillAiPersonalContextAccessManager()) {
    access_manager->PrefetchContext(types);
  }
}

}  // namespace

AutofillAiManager::AutofillAiManager(AutofillClient* client)
    : client_(CHECK_DEREF(client)) {
  autofill_managers_observation_.Observe(
      client, ScopedAutofillManagersObservation::InitializationPolicy::
                  kObservePreexistingManagers);
  if (AutofillAiPersonalContextAccessManager* access_manager =
          client_->GetAutofillAiPersonalContextAccessManager()) {
    autofill_ai_personal_context_access_manager_observation_.Observe(
        access_manager);
  }
}

AutofillAiManager::~AutofillAiManager() = default;

void AutofillAiManager::OnAutofillAiSuggestionsShown(
    const FormStructure& form,
    const AutofillField& field,
    base::span<const Suggestion> shown_suggestions,
    const AutofillSuggestionDelegate::SuggestionUiMetadata& metadata,
    ukm::SourceId ukm_source_id,
    UpdateSuggestionsCallback update_suggestions_callback) {
  // For sub-popups, only process fillable `kFillAutofillAi` suggestions (such
  // as domain-fallback order or shipment submenus), ignoring action or
  // attribution submenus.
  if (metadata.is_subpopup() &&
      !std::ranges::contains(shown_suggestions, SuggestionType::kFillAutofillAi,
                             &Suggestion::type)) {
    return;
  }
  if (update_suggestions_callback) {
    generate_suggestions_and_update_popup_callback_ =
        base::BindRepeating(&AutofillAiManager::GenerateAndUpdateSuggestions,
                            GetWeakPtr(), form.global_id(), field.global_id(),
                            std::move(update_suggestions_callback));
  } else {
    generate_suggestions_and_update_popup_callback_.Reset();
  }
  if (last_logged_ukm_source_id_ != ukm_source_id &&
      !form.server_predictions_received_timestamp().is_null()) {
    base::TimeDelta duration =
        base::TimeTicks::Now() - form.server_predictions_received_timestamp();
    base::UmaHistogramLongTimes(
        "Autofill.Ai.TimingInterval."
        "LoadedServerPredictionsToSuggestionsShown",
        duration);
    last_logged_ukm_source_id_ = ukm_source_id;
  }

  std::vector<const EntityInstance*> entities_suggested;
  for (const Suggestion& suggestion : shown_suggestions) {
    if (suggestion.type != SuggestionType::kFillAutofillAi) {
      continue;
    }
    if (const auto* payload =
            std::get_if<Suggestion::AutofillAiPayload>(&suggestion.payload)) {
      if (base::optional_ref<const EntityInstance> entity =
              client_->GetEntityDataManager()->GetEntityInstance(
                  payload->guid)) {
        entities_suggested.push_back(entity.as_ptr());
      }
    }
  }
  logger_.OnSuggestionsShown(form, field, entities_suggested, ukm_source_id);

  user_suggestion_interactions_per_form_.SuggestionsShown(form, field);

  if (std::ranges::contains(shown_suggestions,
                            SuggestionType::kAutofillAiPrivateInferenceNotice,
                            &Suggestion::type)) {
    if (PrefService* const prefs = client_->GetPrefs()) {
      prefs->SetTime(prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp,
                     base::Time::Now());
    }
  }
}

void AutofillAiManager::OnFormInteracted(const FormStructure& form,
                                         const AutofillField& field,
                                         ukm::SourceId ukm_source_id) {
  if (last_logged_ukm_source_id_for_interaction_ != ukm_source_id &&
      !form.server_predictions_received_timestamp().is_null()) {
    const DenseSet<EntityType> relevant_entities =
        GetRelevantEntityTypesForFields(form.fields());
    if (!relevant_entities.empty()) {
      base::TimeDelta duration =
          base::TimeTicks::Now() - form.server_predictions_received_timestamp();
      base::UmaHistogramLongTimes(
          "Autofill.Ai.TimingInterval."
          "LoadedServerPredictionsToFirstInteraction",
          duration);
      last_logged_ukm_source_id_for_interaction_ = ukm_source_id;
    }
  }

  if (last_logged_ukm_source_id_for_cache_readiness_ != ukm_source_id) {
    if (std::optional<EntityType> supported_type =
            GetSupportedEntityTypeForField(form, field)) {
      AutofillAiPersonalContextAccessManager* access_manager =
          client_->GetAutofillAiPersonalContextAccessManager();
      if (access_manager) {
        LogPersonalContextCacheReadinessOnFirstInteraction(
            *supported_type,
            GetCacheReadinessState(*access_manager,
                                   client_->GetEntityDataManager(),
                                   *supported_type));
        last_logged_ukm_source_id_for_cache_readiness_ = ukm_source_id;
      }
    }
  }
}

std::optional<EntityType> AutofillAiManager::GetSupportedEntityTypeForField(
    const FormStructure& form,
    const AutofillField& field) const {
  if (field.Type().GetAutofillAiTypes().empty()) {
    return std::nullopt;
  }
  for (const auto& [entity_type, fields_with_type] :
       RationalizeAndDetermineAttributeTypes(form.fields(), field.section())) {
    if (std::ranges::any_of(fields_with_type,
                            [&](const AutofillFieldWithAttributeType& f) {
                              return f.field->global_id() == field.global_id();
                            })) {
      if (MayPerformAutofillAiAction(
              *client_, AutofillAiAction::kTypeSupportsAmbientAutofillData,
              entity_type)) {
        return entity_type;
      }
    }
  }
  return std::nullopt;
}

void AutofillAiManager::OnDidFillSuggestion(
    const EntityInstance& entity,
    const FormStructure& form,
    const AutofillField& trigger_field,
    base::span<const AutofillField* const> filled_fields,
    ukm::SourceId ukm_source_id) {
  logger_.OnDidFillSuggestion(form, trigger_field, entity, ukm_source_id);
  for (const AutofillField* const field : filled_fields) {
    logger_.OnDidFillField(form, CHECK_DEREF(field), entity, ukm_source_id);
  }
  EntityDataManager* entity_manager = client_->GetEntityDataManager();
  if (!entity_manager) {
    return;
  }
  entity_manager->RecordEntityUsed(entity.guid(), base::Time::Now());
  user_suggestion_interactions_per_form_.SuggestionAccepted(form, filled_fields,
                                                            entity);
}

void AutofillAiManager::OnEditedAutofilledField(const FormStructure& form,
                                                const AutofillField& field,
                                                ukm::SourceId ukm_source_id) {
  logger_.OnEditedAutofilledField(form, field, ukm_source_id);
}

void AutofillAiManager::OnFieldTypesDetermined(AutofillManager& manager,
                                               FormGlobalId form_id,
                                               FieldTypeSource source) {
  if (const FormStructure* form = manager.FindCachedFormById(form_id)) {
    UpdateLoggerReadinessData(*form);
  }
}

void AutofillAiManager::OnAfterLoadedServerPredictions(
    AutofillManager& manager,
    base::span<const FormGlobalId> forms) {
  if (base::FeatureList::IsEnabled(features::kAutofillAmbientAutofill) &&
      MayPerformAutofillAiAction(*client_,
                                 AutofillAiAction::kAmbientAutofill)) {
    PrefetchAmbientAutofillContext(*client_, manager);
  }
}

void AutofillAiManager::OnPrefetchContextComplete(
    const AutofillAiPersonalContextAccessManager& manager,
    std::optional<base::span<const EntityInstance>> entities) {
  if (!std::ranges::contains(client_->GetAutofillSuggestions(),
                             SuggestionType::kFetchingAmbientData,
                             &Suggestion::type)) {
    return;
  }

  if (!entities.has_value()) {
    client_->ShowAutofillAiPreFetchFailureNotification();
  }

  if (generate_suggestions_and_update_popup_callback_) {
    generate_suggestions_and_update_popup_callback_.Run();
  }
}

void AutofillAiManager::UpdateLoggerReadinessData(const FormStructure& form) {
  const DenseSet<EntityType> relevant_entities =
      GetRelevantEntityTypesForFields(form.fields());
  const EntityDataManager* entity_manager = client_->GetEntityDataManager();
  if (relevant_entities.empty() || !entity_manager) {
    return;
  }
  logger_.OnFormHasDataToFill(form.global_id(), relevant_entities,
                              entity_manager->GetEntityInstances());
}

std::optional<RecentUserAutofillAiInteractionsForHats::InteractionDetails>
AutofillAiManager::GetRecentUserInteractionForHats(FormGlobalId form_id) const {
  return user_suggestion_interactions_per_form_.GetRecentUserInteraction(
      form_id);
}

void AutofillAiManager::OnFormSubmitted(const FormStructure& form,
                                        ukm::SourceId ukm_source_id) {
  logger_.RecordFormMetrics(form, ukm_source_id, /*submission_state=*/true,
                            GetAutofillAiOptInStatus(*client_));
}

bool AutofillAiManager::MaybeShowWalletReminderNotice(
    const FormStructure& form) {
  std::optional<RecentUserAutofillAiInteractionsForHats::InteractionDetails>
      interaction =
          user_suggestion_interactions_per_form_.GetRecentUserInteraction(
              form.global_id());
  if (!interaction || interaction->entity_type_accepted.empty() ||
      interaction->accepted_entity_record_type.empty()) {
    return false;
  }

  payments::WalletReminderNoticeManager* notice_manager =
      client_->GetWalletReminderNoticeManager();
  if (notice_manager && notice_manager->IsWalletReminderNoticeEligible(
                            interaction->entity_type_accepted.back(),
                            interaction->accepted_entity_record_type.back())) {
    notice_manager->ShowWalletReminderNotice(
        payments::WalletReminderNoticeManager::FlowType::kWalletPass);
    return true;
  }
  return false;
}

std::vector<Suggestion> AutofillAiManager::GetSuggestions(
    const FormStructure& form,
    const FormFieldData& trigger_field) {
  AutofillAiSuggestionGenerator suggestion_generator;
  std::vector<Suggestion> suggestions;
  const AutofillField* autofill_field =
      form.GetFieldById(trigger_field.global_id());

  auto on_suggestions_generated =
      [&suggestions](
          SuggestionGenerator::ReturnedSuggestions returned_suggestions) {
        suggestions = std::move(returned_suggestions.second);
      };

  // Since the `on_suggestions_generated` callback is called synchronously, we
  // can assume that `suggestions` will hold the correct value.
  suggestion_generator.GenerateSuggestions(form.ToFormData(), trigger_field,
                                           &form, autofill_field, *client_,
                                           on_suggestions_generated);
  return suggestions;
}

base::WeakPtr<AutofillAiManager> AutofillAiManager::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void AutofillAiManager::GenerateAndUpdateSuggestions(
    FormGlobalId form_id,
    FieldGlobalId field_id,
    UpdateSuggestionsCallback callback) {
  for (AutofillDriver* driver :
       client_->GetAutofillDriverFactory().GetExistingDrivers()) {
    auto [form, field] =
        driver->GetAutofillManager().FindFormAndField(form_id, field_id);
    if (form && field) {
      callback.Run(GetSuggestions(*form, *field));
      return;
    }
  }
}

}  // namespace autofill
