// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/extend.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/optional_ref.h"
#include "components/autofill/core/browser/autofill_ai_form_rationalization.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/personal_context_entity_metadata_manager.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/form_processing/autofill_ai/determine_attribute_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_driver_factory.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_import_util.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_wallet_util.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_logger.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/ml_model/autofill_ai/autofill_ai_model_executor.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/network/autofill_ai/wallet_pass_access_manager.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/browser/permissions/autofill_ai/autofill_ai_permission_util.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_save_strike_database_by_attribute.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_save_strike_database_by_host.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_update_strike_database.h"
#include "components/autofill/core/browser/studies/hats_surveys_util.h"
#include "components/autofill/core/browser/suggestions/autofill_ai/autofill_ai_suggestion_generator.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_generator.h"
#include "components/autofill/core/common/autofill_debug_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_internals/log_message.h"
#include "components/autofill/core/common/autofill_internals/logging_scope.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/logging/log_macros.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/consent_auditor/consent_auditor.h"
#include "components/wallet/core/common/wallet_features.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace autofill {

namespace {

// Given an `entity`, returns the string to use as a strike key for each entry
// in `entity.type().strike_keys()`.
std::vector<std::string> GetAttributeStrikeKeys(
    const EntityInstance& entity,
    const base::i18n::LanguageTag& app_locale) {
  auto value_for_strike_key = [&](DenseSet<AttributeType> types) {
    // A list of (attribute_type_name, attribute_value) pairs.
    std::vector<std::pair<std::string, std::string>> key_value_pairs =
        base::ToVector(types, [&](AttributeType attribute_type) {
          base::optional_ref<const AttributeInstance> attribute =
              entity.attribute(attribute_type);
          return std::pair(
              std::string(attribute_type.name_as_string()),
              attribute
                  ? base::UTF16ToUTF8(attribute->GetCompleteInfo(app_locale))
                  : std::string());
        });

    // We sort the keys to ensure they remain stable even if the ordering in
    // the DenseSet changes.
    std::ranges::sort(key_value_pairs);

    // Now join them to create a strike key of the following format:
    // "attribute_type_name1;attribute_value1;attribute_type_name2;..."
    std::vector<std::string> string_pieces;
    string_pieces.reserve(2 * key_value_pairs.size());
    for (auto& [key, value] : key_value_pairs) {
      string_pieces.emplace_back(std::move(key));
      string_pieces.emplace_back(std::move(value));
    }
    // Hash the result to avoid storing potentially sensitive data unencrypted
    // on the disk.
    return base::NumberToString(
        StrToHash64Bit(base::JoinString(string_pieces, ";")));
  };

  return base::ToVector(entity.type().strike_keys(), value_for_strike_key);
}

EntityInstance GetMergedEntity(
    const EntityInstance& observed_entity,
    const EntityInstance& saved_entity,
    const EntityInstance::EntityMergeability& mergeability,
    EntityInstance::RecordType target_record_type) {
  // This will contain the attributes of the new merged entity.
  base::flat_set<AttributeInstance, AttributeInstance::CompareByType>
      new_attributes = mergeability.mergeable_attributes;
  // First add the attributes from the observed entity since the saved
  // entity only has masked attributes.
  new_attributes.insert_range(observed_entity.attributes());
  // Add the remaining attributes from the saved entity.
  new_attributes.insert_range(saved_entity.attributes());
  auto record_type_data = [&] -> EntityInstance::RecordTypeData {
    switch (target_record_type) {
      case EntityInstance::RecordType::kLocal:
        return EntityInstance::LocalRecordTypePayload{};
      case EntityInstance::RecordType::kServerWallet: {
        // `observed_entity` is extracted from a form submission and never has a
        // management URL. If `saved_entity` is already a Wallet entity (an
        // update), preserve its management URL. If `saved_entity` is a local
        // entity being migrated to Wallet, `std::get_if` returns nullptr and
        // the management URL is default-constructed to empty until provisioned
        // by the Wallet backend.
        const EntityInstance::WalletRecordTypePayload* saved_payload =
            std::get_if<EntityInstance::WalletRecordTypePayload>(
                &saved_entity.record_type_data());
        return EntityInstance::WalletRecordTypePayload{
            .management_url =
                saved_payload ? saved_payload->management_url : GURL()};
      }
      case EntityInstance::RecordType::kPersonalContext:
        // pContext entities are read-only.
        NOTREACHED();
    }
    NOTREACHED();
  }();
  return EntityInstance(saved_entity.type(), std::move(new_attributes),
                        saved_entity.guid(), saved_entity.nickname(),
                        base::Time::Now(), saved_entity.use_count(),
                        base::Time::Now(), std::move(record_type_data),
                        EntityInstance::AreAttributesReadOnly(false),
                        /*frecency_override=*/"");
}

// Returns true if `entity` is a masked personal context entity that the user
// has explicitly confirmed during verification.
bool IsConfirmedPersonalContextEntity(
    const PersonalContextEntityMetadataManager& metadata_manager,
    const EntityInstance& entity) {
  return entity.record_type() == EntityInstance::RecordType::kPersonalContext &&
         entity.IsMaskedEntity() && metadata_manager.IsConfirmed(entity);
}

// Returns true if `observed_entity` is already covered by an existing entity in
// `saved_entities` (with identical or additional fields) and should not trigger
// a save prompt:
// - Don't save if a local or Wallet entity already has all submitted fields.
// - Don't save if an unconfirmed personal context entity already has all
//   submitted fields (unless another personal context entity with all submitted
//   fields was confirmed).
bool IsAlreadyCoveredBySavedEntity(
    base::span<const EntityInstance> saved_entities,
    base::span<const std::optional<EntityInstance::EntityMergeability>>
        mergeabilities,
    bool has_confirmed_pcontext_superset) {
  for (const auto [mergeability, saved_entity] :
       std::views::zip(mergeabilities, saved_entities)) {
    if (!mergeability || !mergeability->is_subset) {
      continue;
    }
    switch (saved_entity.record_type()) {
      case EntityInstance::RecordType::kLocal:
      case EntityInstance::RecordType::kServerWallet:
        return true;
      case EntityInstance::RecordType::kPersonalContext:
        if (!has_confirmed_pcontext_superset) {
          return true;
        }
        break;
    }
  }
  return false;
}

// Returns the first confirmed personal context entity in `saved_entities` whose
// corresponding entry in `mergeabilities` indicates that the observed entity is
// an unedited subset of it, or `std::nullopt` if none exists (or if saving
// confirmed personal context entities is disabled).
base::optional_ref<const EntityInstance>
FindSupersetConfirmedPersonalContextEntity(
    const AutofillClient& client,
    base::span<const EntityInstance> saved_entities,
    base::span<const std::optional<EntityInstance::EntityMergeability>>
        mergeabilities) {
  if (!base::FeatureList::IsEnabled(
          features::kAutofillAiSaveConfirmedPersonalContextEntities)) {
    return std::nullopt;
  }
  const PersonalContextEntityMetadataManager* metadata_manager =
      client.GetPersonalContextEntityMetadataManager();
  if (!metadata_manager) {
    return std::nullopt;
  }
  for (const auto [mergeability, saved_entity] :
       std::views::zip(mergeabilities, saved_entities)) {
    // Only match unedited subsets (`mergeability->is_subset`); if the user
    // edited the form, only the filled form values should be offered for
    // saving.
    if (mergeability && mergeability->is_subset &&
        IsConfirmedPersonalContextEntity(*metadata_manager, saved_entity)) {
      return saved_entity;
    }
  }
  return std::nullopt;
}

// Constructs a save candidate from `observed_entity` and `pcontext_entity`,
// keeping the unmasked values submitted in `observed_entity`, backfilling
// unsubmitted unmasked attributes from `pcontext_entity`, and omitting any
// remaining masked attributes.
EntityInstance GetMergedPersonalContextEntity(
    const EntityInstance& observed_entity,
    const EntityInstance& pcontext_entity) {
  base::flat_set<AttributeInstance, AttributeInstance::CompareByType>
      new_attributes(observed_entity.attributes().begin(),
                     observed_entity.attributes().end());
  // Seed `new_attributes` from `observed_entity` first so unmasked form values
  // take precedence over `pcontext_entity`, and skip any remaining `masked()`
  // attributes since truncated masks cannot be saved as a user-owned entity.
  for (const AttributeInstance& attribute : pcontext_entity.attributes()) {
    if (!attribute.masked()) {
      new_attributes.insert(attribute);
    }
  }
  return EntityInstance(observed_entity.type(), std::move(new_attributes),
                        observed_entity.guid(), observed_entity.nickname(),
                        observed_entity.date_modified(),
                        observed_entity.use_count(), observed_entity.use_date(),
                        observed_entity.record_type_data(),
                        observed_entity.are_attributes_read_only(),
                        /*frecency_override=*/"");
}

// Returns whether saving an entity with the given (`type`, `record_type`)
// combination is asynchronous. If saving an entity of the given
// (`type`, `record_type`) is not supported, the function returns false.
bool IsSaveAsynchronous(EntityType type,
                        EntityInstance::RecordType record_type) {
  return GetWalletPassType(type, record_type) ==
         EntityInstance::WalletPassType::kPrivate;
}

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

AutofillAiManager::EntityImportPromptCandidate::EntityImportPromptCandidate(
    AutofillClient::AutofillAiImportPromptType prompt_type,
    const EntityInstance& candidate_entity)
    : prompt_type(prompt_type), candidate_entity(candidate_entity) {}

AutofillAiManager::EntityImportPromptCandidate::EntityImportPromptCandidate(
    const EntityImportPromptCandidate&) = default;

AutofillAiManager::EntityImportPromptCandidate::EntityImportPromptCandidate(
    EntityImportPromptCandidate&&) = default;

AutofillAiManager::EntityImportPromptCandidate&
AutofillAiManager::EntityImportPromptCandidate::operator=(
    const EntityImportPromptCandidate&) = default;

AutofillAiManager::EntityImportPromptCandidate&
AutofillAiManager::EntityImportPromptCandidate::operator=(
    EntityImportPromptCandidate&&) = default;

AutofillAiManager::EntityImportPromptCandidate::~EntityImportPromptCandidate() =
    default;

AutofillAiManager::AutofillAiManager(
    AutofillClient* client,
    strike_database::StrikeDatabaseBase* strike_database)
    : client_(CHECK_DEREF(client)) {
  if (strike_database) {
    save_strike_db_by_attribute_ =
        std::make_unique<AutofillAiSaveStrikeDatabaseByAttribute>(
            strike_database);
    save_strike_db_by_host_ =
        std::make_unique<AutofillAiSaveStrikeDatabaseByHost>(strike_database);
    update_strike_db_ =
        std::make_unique<AutofillAiUpdateStrikeDatabase>(strike_database);
  }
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
                                               FieldTypeSource source,
                                               bool small_forms_were_parsed) {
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

bool AutofillAiManager::OnFormSubmitted(const FormStructure& form,
                                        ukm::SourceId ukm_source_id,
                                        bool allow_prompt) {
  logger_.RecordFormMetrics(form, ukm_source_id, /*submission_state=*/true,
                            GetAutofillAiOptInStatus(*client_));
  // There are a few prompt/import scenarios a user can find, depending on
  // whether they are have 1p availability and the data entered in `form`.
  //
  // 1. The user submits a form with an entity that cannot be deduplicated with
  //    saved data. If the user has Wallet enabled, they will be offered to save
  //    to Wallet. Otherwise, they will be offered to save the data locally.
  // 2. The user submits a form that either contains a superset of a saved
  //    entity or fulfills matching criteria with a saved entity. In this case,
  //    the user will see an update prompt. If the user has Wallet enabled, the
  //    data is written into Wallet and, the original is deleted it if was
  //    local. Otherwise, the update is written to local data.
  // 3. The user submits a form that contains a subset of a locally saved
  //    entity. If the user has Wallet enabled and the resulting entity is not a
  //    duplicate of data saved in Wallet, a save prompt to Wallet is shown. On
  //    acceptance, the local entity is removed.
  return MaybeImportForm(form, ukm_source_id, allow_prompt);
}

bool AutofillAiManager::MaybeImportForm(const FormStructure& form,
                                        ukm::SourceId ukm_source_id,
                                        bool allow_prompt) {
  std::vector<EntityImportPromptCandidate> prompt_candidates =
      GetEntityPromptCandidates(form);
  if (prompt_candidates.empty()) {
    return false;
  }

  auto& [prompt_type, candidate_entity] = prompt_candidates[0];
  LogPromptSuppressionMetrics(
      prompt_type, candidate_entity.type(),
      allow_prompt ? AutofillAiPromptSuppressionCause::kNotSuppressed
                   : AutofillAiPromptSuppressionCause::
                         kSuppressedByHigherPriorityPrompt);
  for (const auto& [suppressed_prompt_type, suppressed_entity] :
       base::span(prompt_candidates).subspan<1>()) {
    LogPromptSuppressionMetrics(
        suppressed_prompt_type, suppressed_entity.type(),
        AutofillAiPromptSuppressionCause::kSuppressedByAutofillAiPrompt);
  }

  if (!allow_prompt) {
    return false;
  }

  std::optional<EntityInstance> old_entity;
  if (prompt_type == AutofillClient::AutofillAiImportPromptType::kUpdate) {
    old_entity = *client_->GetEntityDataManager()->GetEntityInstance(
        candidate_entity.guid());
  }
  const bool is_save_synchronous = !IsSaveAsynchronous(
      candidate_entity.type(), candidate_entity.record_type());
  const bool is_save_prompt =
      prompt_type == AutofillClient::AutofillAiImportPromptType::kSave;
  WalletPassAccessManager* const wallet_pass_access_manager =
      client_->GetWalletPassAccessManager();
  if (wallet_pass_access_manager &&
      IsEligibleForWalletPassDisclosure(is_save_prompt, candidate_entity)) {
    LogWalletNoticeFunnelEvent(
        AutofillAiWalletNoticeFunnelEvents::kFetchingUpsertDetails);
    const EntityType entity_type = candidate_entity.type();
    wallet_pass_access_manager->GetDetailsForUpsertPass(
        entity_type,
        base::BindOnce(&AutofillAiManager::OnGetDetailsForUpsertPassResponse,
                       GetWeakPtr(), form.ToFormData(), ukm_source_id,
                       prompt_type, std::move(candidate_entity),
                       std::move(old_entity), is_save_synchronous));
  } else {
    ShowEntityImportBubble(form.ToFormData(), ukm_source_id, prompt_type,
                           std::move(candidate_entity), std::move(old_entity),
                           is_save_synchronous, /*public_passes_notice=*/{},
                           /*legal_message_token=*/std::nullopt);
  }
  return true;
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

void AutofillAiManager::OnGetDetailsForUpsertPassResponse(
    const FormData& form,
    ukm::SourceId ukm_source_id,
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityInstance new_entity,
    std::optional<EntityInstance> old_entity,
    bool is_save_synchronous,
    base::expected<WalletPassAccessManager::GetDetailsForUpsertPassResponse,
                   wallet::WalletHttpClient::WalletRequestError> response) {
  LegalMessageLines public_passes_notice;
  std::optional<std::string> legal_message_token;
  if (!response.has_value() || !IsValidUpsertPassDetailsResponse(*response)) {
    LogWalletNoticeFunnelEvent(
        AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchError);
    // If fetching details for the upsert pass failed, or if the user should
    // see the legal message notice (`kEligible`) but `legal_message_lines` or
    // `legal_message_token` is empty, fall back to saving locally.
    new_entity =
        new_entity.CopyWithNewRecordType(EntityInstance::RecordType::kLocal);
    is_save_synchronous =
        !IsSaveAsynchronous(new_entity.type(), new_entity.record_type());
  } else {
    LogWalletNoticeFunnelEvent(
        AutofillAiWalletNoticeFunnelEvents::kUpsertDetailsFetchSuccess);
    public_passes_notice = std::move(response->legal_message_lines);
    legal_message_token = std::move(response->legal_message_token);
  }
  ShowEntityImportBubble(form, ukm_source_id, prompt_type,
                         std::move(new_entity), std::move(old_entity),
                         is_save_synchronous, std::move(public_passes_notice),
                         std::move(legal_message_token));
}

void AutofillAiManager::ShowEntityImportBubble(
    const FormData& form,
    ukm::SourceId ukm_source_id,
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityInstance new_entity,
    std::optional<EntityInstance> old_entity,
    bool is_save_synchronous,
    LegalMessageLines public_passes_notice,
    std::optional<std::string> legal_message_token) {
  AutofillClient::EntityImportPromptResultCallback bubble_callback =
      base::BindOnce(
          [](base::WeakPtr<AutofillAiManager> manager, const FormData& form,
             EntityInstance entity, ukm::SourceId ukm_source_id,
             AutofillClient::AutofillAiImportPromptType prompt_type,
             std::optional<std::string> legal_message_token,
             AutofillClient::AutofillAiBubbleResult result,
             std::optional<EntityInstance> edited_entity,
             const AutofillClient::EntityImportUIContext& ui_context) {
            if (manager) {
              manager->HandlePromptResult(form, std::move(entity),
                                          ukm_source_id, prompt_type, result,
                                          std::move(edited_entity), ui_context,
                                          std::move(legal_message_token));
            }
          },
          GetWeakPtr(), form, new_entity, ukm_source_id, prompt_type,
          std::move(legal_message_token));
  client_->ShowEntityImportBubble(
      std::move(new_entity), std::move(old_entity), is_save_synchronous,
      std::move(public_passes_notice), std::move(bubble_callback));
}

void AutofillAiManager::HandlePromptResult(
    const FormData& form,
    EntityInstance entity,
    ukm::SourceId ukm_source_id,
    AutofillClient::AutofillAiImportPromptType prompt_type,
    AutofillClient::AutofillAiBubbleResult result,
    std::optional<EntityInstance> edited_entity,
    const AutofillClient::EntityImportUIContext& ui_context,
    std::optional<std::string> legal_message_token) {
  if (edited_entity) {
    entity = std::exchange(edited_entity, std::nullopt).value();
  }
  logger_.OnImportPromptResult(form, prompt_type, entity.type(),
                               entity.record_type(), result, ukm_source_id);
  EntityDataManager& entity_manager =
      CHECK_DEREF(client_->GetEntityDataManager());

  AddOrClearImportPromptStrikes(prompt_type, result, form.url(), entity);

  if (!DidUserExplicitlyAcceptedImportPrompt(result)) {
    if (legal_message_token && !legal_message_token->empty()) {
      LogWalletNoticeFunnelEvent(
          AutofillAiWalletNoticeFunnelEvents::kEntityNotSaved);
    }
    return;
  }

  // Wallet import eligibility can change while the import bubble is visible
  // (e.g., if the user disables Payments Sync in the settings). If the entity
  // is no longer eligible by the time the user clicks "Accept", we abort the
  // Wallet save.
  if (entity.record_type() == EntityInstance::RecordType::kServerWallet &&
      !MayPerformAutofillAiAction(*client_, AutofillAiAction::kImportToWallet,
                                  entity.type())) {
    if (legal_message_token && !legal_message_token->empty()) {
      LogWalletNoticeFunnelEvent(
          AutofillAiWalletNoticeFunnelEvents::kEntityNotSaved);
    }
    HandleIneligibleWalletFallback(prompt_type, std::move(entity));
    return;
  }

  if (!IsSaveAsynchronous(entity.type(), entity.record_type())) {
    if (legal_message_token && !legal_message_token->empty()) {
      LogWalletNoticeFunnelEvent(
          AutofillAiWalletNoticeFunnelEvents::kEntitySaved);
    }
    entity_manager.AddOrUpdateEntityInstance(std::move(entity),
                                             std::move(legal_message_token));
    return;
  }

  // PersonalContext entities do not support saving,
  // thus the record type must be `kServerWallet`.
  CHECK_EQ(entity.record_type(), EntityInstance::RecordType::kServerWallet);

  base::OnceCallback<void(std::optional<EntityInstance>)> callback =
      base::BindOnce(&HandleWalletUpsertResponse,
                     client_->GetEntityDataManager()->GetWeakPtr(),
                     client_->GetWeakPtr(), prompt_type, entity);

  if (WalletPassAccessManager* wallet_manager =
          client_->GetWalletPassAccessManager()) {
    switch (prompt_type) {
      case AutofillClient::AutofillAiImportPromptType::kSave:
      case AutofillClient::AutofillAiImportPromptType::kMigrate: {
        consent_auditor::ConsentAuditor::SessionId session_id;
        // When the feature flag is disabled, `SaveWalletEntityInstance()`
        // doesn't require a valid `session_id`.
        if (base::FeatureList::IsEnabled(
                wallet::features::kWalletApiPrivatePassesConsent)) {
          CHECK(!ui_context.accepted_consent_string_ids.empty());
          CHECK(ui_context.accept_button_string_id.has_value());
          session_id = RecordWalletPrivatePassConsent(
              ui_context.accepted_consent_string_ids,
              ui_context.accept_button_string_id.value(),
              *client_->GetConsentAuditor(), *client_->GetIdentityManager());
        }
        wallet_manager->SaveWalletEntityInstance(entity, session_id,
                                                 std::move(callback));
        break;
      }
      case AutofillClient::AutofillAiImportPromptType::kUpdate: {
        wallet_manager->UpdateWalletEntityInstance(entity, std::move(callback));
        break;
      }
    }
  }
}

void AutofillAiManager::HandleIneligibleWalletFallback(
    AutofillClient::AutofillAiImportPromptType prompt_type,
    EntityInstance entity) {
  // `HandlePromptResult()` is called synchronously from the UI's button
  // handler. Attempting to close the bubble (which remains open for private
  // passes) in the same call would destroy it while it's executing.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<AutofillAiManager> self,
             AutofillClient::AutofillAiImportPromptType prompt_type,
             EntityInstance entity) {
            if (!self) {
              return;
            }
            EntityDataManager* entity_manager =
                self->client_->GetEntityDataManager();
            if (!entity_manager) {
              return;
            }

            self->client_->CloseEntityImportBubble();

            switch (prompt_type) {
              case AutofillClient::AutofillAiImportPromptType::kSave:
                // Fall back to a local save.
                entity_manager->AddOrUpdateEntityInstance(
                    entity.CopyWithNewRecordType(
                        EntityInstance::RecordType::kLocal));
                self->client_->ShowAutofillAiLocalSaveNotification();
                break;
              case AutofillClient::AutofillAiImportPromptType::kMigrate:
              case AutofillClient::AutofillAiImportPromptType::kUpdate:
                // Show the failure toast for update and migration.
                self->client_->ShowAutofillAiSaveToWalletFailureNotification();
                break;
            }
          },
          GetWeakPtr(), prompt_type, std::move(entity)));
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

LogManager* AutofillAiManager::GetCurrentLogManager() {
  return client_->GetCurrentLogManager();
}

void AutofillAiManager::AddOrClearImportPromptStrikes(
    AutofillClient::AutofillAiImportPromptType prompt_type,
    AutofillClient::AutofillAiBubbleResult result,
    const GURL& url,
    const EntityInstance& entity) {
  switch (prompt_type) {
    case AutofillClient::AutofillAiImportPromptType::kSave:
    case AutofillClient::AutofillAiImportPromptType::kMigrate:
      if (DidUserExplicitlyAcceptedImportPrompt(result)) {
        ClearStrikesForSave(url, entity);
      } else if (DidUserExplicitlyDeclineImportPrompt(result)) {
        AddStrikeForSaveAttempt(url, entity);
      }
      break;
    case AutofillClient::AutofillAiImportPromptType::kUpdate:
      if (DidUserExplicitlyAcceptedImportPrompt(result)) {
        ClearStrikesForUpdate(entity.guid());
      } else if (DidUserExplicitlyDeclineImportPrompt(result)) {
        AddStrikeForUpdateAttempt(entity.guid());
      }
      break;
  }
}

void AutofillAiManager::AddStrikeForSaveAttempt(const GURL& url,
                                                const EntityInstance& entity) {
  if (save_strike_db_by_host_ && url.is_valid() && url.has_host()) {
    save_strike_db_by_host_->AddStrike(
        AutofillAiSaveStrikeDatabaseByHost::GetId(
            entity.type().name_as_string(), url.GetHost()));
  }
  if (save_strike_db_by_attribute_) {
    for (const std::string& key :
         GetAttributeStrikeKeys(entity, client_->GetAppLocale())) {
      save_strike_db_by_attribute_->AddStrike(key);
    }
  }
}

void AutofillAiManager::AddStrikeForUpdateAttempt(
    const EntityInstance::EntityId& entity_uuid) {
  if (update_strike_db_) {
    update_strike_db_->AddStrike(*entity_uuid);
  }
}

void AutofillAiManager::ClearStrikesForSave(const GURL& url,
                                            const EntityInstance& entity) {
  if (save_strike_db_by_host_ && url.is_valid() && url.has_host()) {
    save_strike_db_by_host_->ClearStrikes(
        AutofillAiSaveStrikeDatabaseByHost::GetId(
            entity.type().name_as_string(), url.GetHost()));
  }
  if (save_strike_db_by_attribute_) {
    for (const std::string& key :
         GetAttributeStrikeKeys(entity, client_->GetAppLocale())) {
      save_strike_db_by_attribute_->ClearStrikes(key);
    }
  }
}

void AutofillAiManager::ClearStrikesForUpdate(
    const EntityInstance::EntityId& entity_uuid) {
  if (update_strike_db_) {
    update_strike_db_->ClearStrikes(*entity_uuid);
  }
}

bool AutofillAiManager::IsSaveBlockedByStrikeDatabase(
    const GURL& url,
    const EntityInstance& entity) const {
  if (!save_strike_db_by_host_ ||
      save_strike_db_by_host_->ShouldBlockFeature(
          AutofillAiSaveStrikeDatabaseByHost::GetId(
              entity.type().name_as_string(), url.GetHost()))) {
    return true;
  }

  if (!save_strike_db_by_attribute_ ||
      std::ranges::any_of(
          GetAttributeStrikeKeys(entity, client_->GetAppLocale()),
          [&](const std::string& key) {
            return save_strike_db_by_attribute_->ShouldBlockFeature(key);
          })) {
    return true;
  }

  return false;
}

bool AutofillAiManager::IsUpdateBlockedByStrikeDatabase(
    const EntityInstance::EntityId& entity_uuid) const {
  return !update_strike_db_ ||
         update_strike_db_->ShouldBlockFeature(*entity_uuid);
}

base::WeakPtr<AutofillAiManager> AutofillAiManager::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

std::vector<AutofillAiManager::EntityImportPromptCandidate>
AutofillAiManager::GetEntityPromptCandidates(const FormStructure& form) {
  const EntityDataManager* entity_manager = client_->GetEntityDataManager();
  if (!entity_manager) {
    LOG_AF(GetCurrentLogManager())
        << LoggingScope::kAutofillAi << LogMessage::kAutofillAi
        << "Entity data manager is not available";
    return {};
  }
  base::span<const EntityInstance> saved_entities =
      entity_manager->GetEntityInstances();
  std::vector<EntityInstance> observed_entities =
      GetPossibleEntitiesFromSubmittedForm(form.fields(), *client_);
  std::erase_if(observed_entities, [&](const EntityInstance& entity) {
    return !MayPerformAutofillAiAction(*client_, AutofillAiAction::kImport,
                                       entity.type());
  });
  std::ranges::sort(observed_entities, EntityInstance::ImportOrder);

  std::vector<std::vector<std::optional<EntityInstance::EntityMergeability>>>
      mergeabilities = base::ToVector(
          observed_entities, [&](const EntityInstance& observed_entity) {
            return base::ToVector(
                saved_entities, [&](const EntityInstance& saved_entity) {
                  return saved_entity.type() == observed_entity.type()
                             ? std::optional(saved_entity.GetEntityMergeability(
                                   observed_entity))
                             : std::nullopt;
                });
          });

  std::vector<EntityImportPromptCandidate> prompt_candidates;

  // Populate the list of candidates, adding save, update and migrate candidates
  // in that order, given that this is the order of priority of those prompts
  // relative to each other.
  base::Extend(prompt_candidates,
               GetSavePromptCandidates(observed_entities, saved_entities, form,
                                       mergeabilities));
  base::Extend(prompt_candidates,
               GetUpdatePromptCandidates(observed_entities, saved_entities,
                                         mergeabilities));
  base::Extend(prompt_candidates, GetMigratePromptCandidates(
                                      observed_entities, saved_entities, form));

  return prompt_candidates;
}

std::vector<AutofillAiManager::EntityImportPromptCandidate>
AutofillAiManager::GetSavePromptCandidates(
    base::span<const EntityInstance> observed_entities,
    base::span<const EntityInstance> saved_entities,
    const FormStructure& form,
    const std::vector<
        std::vector<std::optional<EntityInstance::EntityMergeability>>>&
        entities_mergeabilities) const {
  std::vector<EntityImportPromptCandidate> save_candidates;
  for (const auto [observed_entity, mergeabilities] :
       std::views::zip(observed_entities, entities_mergeabilities)) {
    base::optional_ref<const EntityInstance> confirmed_pcontext_entity =
        FindSupersetConfirmedPersonalContextEntity(*client_, saved_entities,
                                                   mergeabilities);
    if (IsAlreadyCoveredBySavedEntity(saved_entities, mergeabilities,
                                      /*has_confirmed_pcontext_superset=*/
                                      confirmed_pcontext_entity.has_value())) {
      continue;
    }
    // If `observed_entity` is not mergeable with any non-readonly saved entity,
    // we should show a save prompt for it. Read-only saved entities are ignored
    // here because they cannot be updated.
    bool has_non_readonly_mergeable_entity = false;
    for (auto [mergeability, saved_entity] :
         std::views::zip(mergeabilities, saved_entities)) {
      if (mergeability && !mergeability->mergeable_attributes.empty()) {
        // Read-only entities cannot be updated, so they do not block saving the
        // observed entity as a new entity. However, this save-promoting
        // behavior is restricted to personal context entities (which are
        // read-only by design, so the only way to save edits is to create a new
        // user-owned entity). For other read-only entities (like read-only
        // local/wallet entities), we still block showing a save prompt.
        if (!saved_entity.are_attributes_read_only() ||
            saved_entity.record_type() !=
                EntityInstance::RecordType::kPersonalContext) {
          has_non_readonly_mergeable_entity = true;
          break;
        }
      }
    }
    if (!has_non_readonly_mergeable_entity) {
      EntityInstance candidate_entity =
          confirmed_pcontext_entity
              ? GetMergedPersonalContextEntity(observed_entity,
                                               *confirmed_pcontext_entity)
              : observed_entity;
      if (!IsSaveBlockedByStrikeDatabase(form.source_url(), candidate_entity)) {
        save_candidates.emplace_back(
            AutofillClient::AutofillAiImportPromptType::kSave,
            std::move(candidate_entity));
      }
    }
  }
  return save_candidates;
}

std::vector<AutofillAiManager::EntityImportPromptCandidate>
AutofillAiManager::GetUpdatePromptCandidates(
    base::span<const EntityInstance> observed_entities,
    base::span<const EntityInstance> saved_entities,
    const std::vector<
        std::vector<std::optional<EntityInstance::EntityMergeability>>>&
        entities_mergeabilities) const {
  std::vector<EntityImportPromptCandidate> update_candidates;
  for (const auto [observed_entity, mergeabilities] :
       std::views::zip(observed_entities, entities_mergeabilities)) {
    // Discard `observed_entity` if it is a subset of some saved entity.
    if (std::ranges::any_of(
            mergeabilities,
            [](const std::optional<EntityInstance::EntityMergeability>&
                   mergeability) {
              return mergeability && mergeability->is_subset;
            })) {
      continue;
    }

    // For each saved entity that is mergeable with `observed_entity`, we should
    // add an update prompt candidate.
    for (auto [mergeability, saved_entity] :
         std::views::zip(mergeabilities, saved_entities)) {
      if (!mergeability || mergeability->mergeable_attributes.empty() ||
          saved_entity.are_attributes_read_only() ||
          IsUpdateBlockedByStrikeDatabase(saved_entity.guid())) {
        continue;
      }
      if (base::FeatureList::IsEnabled(
              features::kAutofillAiWalletPrivatePasses)) {
        // If the record type changes, it's a migration.
        if (saved_entity.record_type() != observed_entity.record_type()) {
          continue;
        }
      } else {
        // Do not update a server entity into a local entity.
        if (saved_entity.record_type() ==
                EntityInstance::RecordType::kServerWallet &&
            observed_entity.record_type() ==
                EntityInstance::RecordType::kLocal) {
          continue;
        }
      }
      update_candidates.emplace_back(
          AutofillClient::AutofillAiImportPromptType::kUpdate,
          GetMergedEntity(observed_entity, saved_entity, *mergeability,
                          observed_entity.record_type()));
    }
  }
  return update_candidates;
}

std::vector<AutofillAiManager::EntityImportPromptCandidate>
AutofillAiManager::GetMigratePromptCandidates(
    base::span<const EntityInstance> observed_entities,
    base::span<const EntityInstance> saved_entities,
    const FormStructure& form) const {
  std::vector<const EntityInstance*> saved_local_entities;
  std::vector<const EntityInstance*> saved_server_entities;
  for (const EntityInstance& entity : saved_entities) {
    switch (entity.record_type()) {
      case EntityInstance::RecordType::kLocal:
        // Do not add entity types that cannot be upstreamed.
        if (MayPerformAutofillAiAction(
                *client_, AutofillAiAction::kImportToWallet, entity.type())) {
          saved_local_entities.push_back(&entity);
        }
        break;
      case EntityInstance::RecordType::kServerWallet:
        saved_server_entities.push_back(&entity);
        break;
      case EntityInstance::RecordType::kPersonalContext:
        // kPersonalContext entities are linked to a database in the
        // Personal Context component. They must not be saved to the
        // server to ensure they can be deleted if the source is removed.
        break;
    }
  }

  // Keep only local entities that are not a subset of a server entity,
  // otherwise they would be duplicated on the server.
  std::erase_if(saved_local_entities, [&](const EntityInstance* local_entity) {
    return std::ranges::any_of(
        saved_server_entities, [&](const EntityInstance* server_entity) {
          return local_entity->IsSubsetOf(*server_entity);
        });
  });
  // Prioritize recently used entities.
  std::ranges::sort(saved_local_entities,
                    [](const EntityInstance* lhs, const EntityInstance* rhs) {
                      return EntityInstance::MigrationOrder(*lhs, *rhs);
                    });

  std::vector<EntityImportPromptCandidate> migrate_candidates;
  for (const EntityInstance& observed_entity : observed_entities) {
    // Note that the migration prompt uses the regular save prompt strike
    // database.
    if (IsSaveBlockedByStrikeDatabase(form.source_url(), observed_entity)) {
      continue;
    }

    for (const EntityInstance* local_entity : saved_local_entities) {
      if (local_entity->type() != observed_entity.type()) {
        continue;
      }
      if (!base::FeatureList::IsEnabled(
              features::kAutofillAiWalletPrivatePasses)) {
        if (observed_entity.IsSubsetOf(*local_entity)) {
          migrate_candidates.emplace_back(
              AutofillClient::AutofillAiImportPromptType::kMigrate,
              local_entity->CopyWithNewRecordType(
                  EntityInstance::RecordType::kServerWallet));
        }
        continue;
      }
      // TODO(crbug.com/449694495): Reuse the mergeabilities computed in
      // `GetEntityPromptCandidates()`.
      EntityInstance::EntityMergeability mergeability =
          local_entity->GetEntityMergeability(observed_entity);
      if (mergeability.is_subset ||
          !mergeability.mergeable_attributes.empty()) {
        migrate_candidates.emplace_back(
            AutofillClient::AutofillAiImportPromptType::kMigrate,
            GetMergedEntity(observed_entity, *local_entity, mergeability,
                            EntityInstance::RecordType::kServerWallet));
      }
    }
  }

  return migrate_candidates;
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
