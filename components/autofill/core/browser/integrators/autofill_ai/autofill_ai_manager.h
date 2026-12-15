// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_AUTOFILL_AI_MANAGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_AUTOFILL_AI_MANAGER_H_

#include <stddef.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_wallet_util.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_logger.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/network/autofill_ai/wallet_pass_access_manager.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_save_strike_database_by_attribute.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_save_strike_database_by_host.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_update_strike_database.h"
#include "components/autofill/core/browser/studies/hats_surveys_util.h"
#include "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/strike_database/strike_database_base.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "url/gurl.h"

namespace autofill {

class AutofillField;
class EntityInstance;
class FormFieldData;
class FormStructure;
struct Suggestion;

// The class for embedder-independent, tab-specific Autofill AI logic. This
// class is owned by the AutofillClient.
class AutofillAiManager
    : public AutofillManager::Observer,
      public AutofillAiPersonalContextAccessManager::Observer {
 public:
  using UpdateSuggestionsCallback =
      base::RepeatingCallback<void(std::vector<Suggestion>)>;

  AutofillAiManager(AutofillClient* client,
                    strike_database::StrikeDatabaseBase* strike_database);
  AutofillAiManager(const AutofillAiManager&) = delete;
  AutofillAiManager& operator=(const AutofillAiManager&) = delete;
  ~AutofillAiManager() override;

  // Generates AutofillAi suggestions.
  virtual std::vector<Suggestion> GetSuggestions(
      const FormStructure& form,
      const FormFieldData& trigger_field);

  // Records submission metrics for `form`. If `allow_prompt` is true and
  // Autofill AI is interested in `form`, attempts to display an import
  // (save/update/migration) bubble. If `allow_prompt` is false, eligible
  // candidates are still evaluated to record prompt suppression metrics
  // (`Autofill.Ai.PromptSuppression.*` and
  // `Autofill.Ai.PromptSuppressionWithCause.*`) as suppressed without
  // displaying any bubble or fetching Wallet upsert details. Returns true if
  // displaying an import bubble was initiated (either synchronously or
  // asynchronously after fetching Wallet upsert details).
  virtual bool OnFormSubmitted(const FormStructure& form,
                               ukm::SourceId ukm_source_id,
                               bool allow_prompt);

  // Displays a `kWalletPass` Wallet reminder notice if the last accepted
  // suggestion on `form` was for an eligible saved Wallet pass. Returns true if
  // a notice was initiated.
  virtual bool MaybeShowWalletReminderNotice(const FormStructure& form);

  // TODO(crbug.com/389629573): The "On*" methods below are used only for
  // logging purposes. Explore different approaches.

  virtual void OnAutofillAiSuggestionsShown(
      const FormStructure& form,
      const AutofillField& field,
      base::span<const Suggestion> shown_suggestions,
      const AutofillSuggestionDelegate::SuggestionUiMetadata& metadata,
      ukm::SourceId ukm_source_id,
      UpdateSuggestionsCallback update_suggestions_callback);
  virtual void OnFormInteracted(const FormStructure& form,
                                const AutofillField& field,
                                ukm::SourceId ukm_source_id);
  virtual void OnDidFillSuggestion(
      const EntityInstance& entity,
      const FormStructure& form,
      const AutofillField& field,
      base::span<const AutofillField* const> filled_fields,
      ukm::SourceId ukm_source_id);
  virtual void OnEditedAutofilledField(const FormStructure& form,
                                       const AutofillField& field,
                                       ukm::SourceId ukm_source_id);

  // AutofillManager::Observer:
  void OnFieldTypesDetermined(AutofillManager& manager,
                              FormGlobalId form_id,
                              FieldTypeSource source,
                              bool small_forms_were_parsed) override;
  void OnAfterLoadedServerPredictions(
      AutofillManager& manager,
      base::span<const FormGlobalId> forms) override;

  // AutofillAiPersonalContextAccessManager::Observer:
  void OnPrefetchContextComplete(
      const AutofillAiPersonalContextAccessManager& manager,
      std::optional<base::span<const EntityInstance>> entities) override;

  // Updates `logger_`'s information about data stored for AutofillAi for
  // `form`.
  void UpdateLoggerReadinessData(const FormStructure& form);

  // Returns the recent user interactions with AutofillAi suggestions relevant
  // for HaTS surveys. Returns `std::nullopt` if there was no recent
  // AutofillAi-related activity on the form with `form_id`.
  std::optional<RecentUserAutofillAiInteractionsForHats::InteractionDetails>
  GetRecentUserInteractionForHats(FormGlobalId form_id) const;

  base::WeakPtr<AutofillAiManager> GetWeakPtr();

 private:
  friend class AutofillAiManagerTestApi;

  // Strike database related methods:
  void AddOrClearImportPromptStrikes(
      AutofillClient::AutofillAiImportPromptType prompt_type,
      AutofillClient::AutofillAiBubbleResult result,
      const GURL& url,
      const EntityInstance& entity);
  void AddStrikeForSaveAttempt(const GURL& url, const EntityInstance& entity);
  void AddStrikeForUpdateAttempt(const EntityInstance::EntityId& entity_uuid);
  void ClearStrikesForSave(const GURL& url, const EntityInstance& entity);
  void ClearStrikesForUpdate(const EntityInstance::EntityId& entity_uuid);
  bool IsSaveBlockedByStrikeDatabase(const GURL& url,
                                     const EntityInstance& entity) const;
  bool IsUpdateBlockedByStrikeDatabase(
      const EntityInstance::EntityId& entity_uuid) const;

  struct EntityImportPromptCandidate {
    EntityImportPromptCandidate() = delete;
    EntityImportPromptCandidate(
        AutofillClient::AutofillAiImportPromptType prompt_type,
        const EntityInstance& candidate_entity);
    EntityImportPromptCandidate(const EntityImportPromptCandidate&);
    EntityImportPromptCandidate(EntityImportPromptCandidate&&);
    EntityImportPromptCandidate& operator=(const EntityImportPromptCandidate&);
    EntityImportPromptCandidate& operator=(EntityImportPromptCandidate&&);
    ~EntityImportPromptCandidate();

    // The type of prompt that this candidate is meant for.
    AutofillClient::AutofillAiImportPromptType prompt_type;
    // The entity that the user would get if they accept the possibly shown
    // save/update/migrate prompt.
    EntityInstance candidate_entity;
  };

  // Given `form` that is observed at submission, returns candidates for showing
  // either save or update prompts. The function returns a map keyed by the type
  // of prompt to be shown and where the value is a list of candidates that
  // qualifies for showing a prompt of the corresponding type. The candidates
  // are ordered in decreasing priority of the corresponding prompt being shown.
  std::vector<EntityImportPromptCandidate> GetEntityPromptCandidates(
      const FormStructure& form);

  // Finds the entities for which AutofillAi should offer a save prompt.
  // - `observed_entities` are the EntityInstances that were extracted from
  //   `form` at form submission.
  // - `saved_entities` are the EntityInstance's already stored for the user.
  // - For each pair (observed_entity[i], saved_entity[j]),
  //   `entity_mergeabilities[i][j]` contains the `EntityMergeability`
  //   information for that pair if the two entities share the same
  //   `EntityType`, and std::nullopt otherwise.
  std::vector<EntityImportPromptCandidate> GetSavePromptCandidates(
      base::span<const EntityInstance> observed_entities,
      base::span<const EntityInstance> saved_entities,
      const FormStructure& form,
      const std::vector<
          std::vector<std::optional<EntityInstance::EntityMergeability>>>&
          entities_mergeabilities) const;

  // Finds the entities for which AutofillAi should offer an update prompt. An
  // update candidate consists of the new entity that would be stored after
  // update, as well as the ID of the old entity to be updated.
  // - `observed_entities` are the EntityInstances extracted at form submission.
  // - `saved_entities` are the EntityInstances already stored for the user.
  // - For each pair (observed_entity[i], saved_entity[j]),
  //   `entity_mergeabilities[i][j]` contains the `EntityMergeability`
  //   information for that pair if the two entities share the same
  //   `EntityType`, and std::nullopt otherwise.
  std::vector<EntityImportPromptCandidate> GetUpdatePromptCandidates(
      base::span<const EntityInstance> observed_entities,
      base::span<const EntityInstance> saved_entities,
      const std::vector<
          std::vector<std::optional<EntityInstance::EntityMergeability>>>&
          entities_mergeabilities) const;

  // Finds the entities for which AutofillAi should offer a migration prompt.
  // A migration candidate consists of the new entity that would be stored after
  // migration, as well as the ID of the old entity to be migrated.
  // - `observed_entities` are the EntityInstances extracted at form submission.
  // - `saved_entities` are the EntityInstance's already stored for the user.
  std::vector<EntityImportPromptCandidate> GetMigratePromptCandidates(
      base::span<const EntityInstance> observed_entities,
      base::span<const EntityInstance> saved_entities,
      const FormStructure& form) const;

  // Evaluates import candidates for `form` and records prompt suppression
  // metrics (`Autofill.Ai.PromptSuppression.*` and
  // `Autofill.Ai.PromptSuppressionWithCause.*`). If `allow_prompt` is true and
  // Autofill AI is interested in `form`, attempts to display an import bubble.
  // Returns true if displaying an import bubble was initiated (either
  // synchronously or asynchronously after fetching Wallet upsert details).
  bool MaybeImportForm(const FormStructure& form,
                       ukm::SourceId ukm_source_id,
                       bool allow_prompt);

  // Handles the logic that needs to run when an import prompt is closed.
  void HandlePromptResult(
      const FormData& form,
      EntityInstance entity,
      ukm::SourceId ukm_source_id,
      AutofillClient::AutofillAiImportPromptType prompt_type,
      AutofillClient::AutofillAiBubbleResult result,
      std::optional<EntityInstance> edited_entity,
      const AutofillClient::EntityImportUIContext& ui_context,
      std::optional<std::string> legal_message_token);

  // Handles the response of `GetDetailsForUpsertPass`. If the request
  // succeeded, `ShowEntityImportBubble` is called with the retrieved legal
  // disclosure details and `legal_message_token`. If the request failed, the
  // entity falls back to a local save (`EntityInstance::RecordType::kLocal`)
  // and `ShowEntityImportBubble` is called without details.
  void OnGetDetailsForUpsertPassResponse(
      const FormData& form,
      ukm::SourceId ukm_source_id,
      AutofillClient::AutofillAiImportPromptType prompt_type,
      EntityInstance new_entity,
      std::optional<EntityInstance> old_entity,
      bool is_save_synchronous,
      base::expected<WalletPassAccessManager::GetDetailsForUpsertPassResponse,
                     wallet::WalletHttpClient::WalletRequestError> response);

  // Displays the entity import bubble on `client_`. If `public_passes_notice`
  // is present, its legal disclosure messages will be shown in the prompt.
  // `legal_message_token` is forwarded to `HandlePromptResult` upon acceptance.
  void ShowEntityImportBubble(
      const FormData& form,
      ukm::SourceId ukm_source_id,
      AutofillClient::AutofillAiImportPromptType prompt_type,
      EntityInstance new_entity,
      std::optional<EntityInstance> old_entity,
      bool is_save_synchronous,
      LegalMessageLines public_passes_notice,
      std::optional<std::string> legal_message_token);

  // Handles the fallback UI and storage logic when a Wallet save is
  // accepted but the user is no longer eligible. This can happen if eligibility
  // changes between the time the prompt is shown and when the user accepts it
  // (e.g., if the user disables Payments Sync in another window).
  void HandleIneligibleWalletFallback(
      AutofillClient::AutofillAiImportPromptType prompt_type,
      EntityInstance entity);

  LogManager* GetCurrentLogManager();

  void GenerateAndUpdateSuggestions(FormGlobalId form_id,
                                    FieldGlobalId field_id,
                                    UpdateSuggestionsCallback callback);

  // Returns the EntityType for which Autofill AI could potentially offer an
  // import prompt (based on the field type), if any.
  std::optional<EntityType> GetSupportedEntityTypeForField(
      const FormStructure& form,
      const AutofillField& field) const;

  // A raw reference to the client, which owns `this` and therefore outlives
  // it.
  const raw_ref<AutofillClient> client_;

  // Logger that records various Autofill AI metrics.
  AutofillAiLogger logger_{&*client_};

  // A strike database for save prompts keyed by (entity_type_name, host).
  std::unique_ptr<AutofillAiSaveStrikeDatabaseByHost> save_strike_db_by_host_;

  // A strike database for save prompts keyed by (entity_type_name,
  // attribute_type_name_1, attribute_value_1, ...).
  std::unique_ptr<AutofillAiSaveStrikeDatabaseByAttribute>
      save_strike_db_by_attribute_;

  // A strike database for update prompts keyed by the guid of the entity that
  // is to be updated.
  std::unique_ptr<AutofillAiUpdateStrikeDatabase> update_strike_db_;

  RecentUserAutofillAiInteractionsForHats
      user_suggestion_interactions_per_form_;

  // Tracks the UKM source ID for which the suggestions shown timing metric was
  // last logged, ensuring it is logged at most once per page.
  ukm::SourceId last_logged_ukm_source_id_ = ukm::kInvalidSourceId;

  // Tracks the UKM source ID for which the first interaction timing metric was
  // last logged, ensuring it is logged at most once per page.
  ukm::SourceId last_logged_ukm_source_id_for_interaction_ =
      ukm::kInvalidSourceId;

  // Tracks the UKM source ID for which the prefetch cache readiness metric was
  // last logged, ensuring it is logged at most once per page.
  ukm::SourceId last_logged_ukm_source_id_for_cache_readiness_ =
      ukm::kInvalidSourceId;

  // Callback to update the shown suggestions.
  base::RepeatingClosure generate_suggestions_and_update_popup_callback_;

  ScopedAutofillManagersObservation autofill_managers_observation_{this};

  base::ScopedObservation<AutofillAiPersonalContextAccessManager,
                          AutofillAiPersonalContextAccessManager::Observer>
      autofill_ai_personal_context_access_manager_observation_{this};

  base::WeakPtrFactory<AutofillAiManager> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_AUTOFILL_AI_MANAGER_H_
