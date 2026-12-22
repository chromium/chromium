// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_IMPORT_AUTOFILL_AI_AUTOFILL_AI_FORM_DATA_IMPORTER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_IMPORT_AUTOFILL_AI_AUTOFILL_AI_FORM_DATA_IMPORTER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/network/autofill_ai/wallet_pass_access_manager.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_save_strike_database_by_attribute.h"
#include "components/autofill/core/browser/strike_databases/autofill_ai/autofill_ai_update_strike_database.h"
#include "components/autofill/core/common/form_data.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "url/gurl.h"

namespace autofill {

class AutofillAiSaveStrikeDatabaseByHost;
class FormStructure;

// Responsible for Autofill AI entity import on form submission, including
// candidate extraction, prompt suppression metrics, import bubble / Wallet
// upsert handling, and strike database management. Owned by `FormDataImporter`.
class AutofillAiFormDataImporter {
 public:
  explicit AutofillAiFormDataImporter(AutofillClient* client);
  AutofillAiFormDataImporter(const AutofillAiFormDataImporter&) = delete;
  AutofillAiFormDataImporter& operator=(const AutofillAiFormDataImporter&) =
      delete;
  virtual ~AutofillAiFormDataImporter();

  // Evaluates import candidates for `form`. If `allow_prompt` is true and
  // Autofill AI is interested in `form`, attempts to display an import
  // (save/update/migration) bubble. If `allow_prompt` is false, eligible
  // candidates are still evaluated to record prompt suppression metrics
  // (`Autofill.Ai.PromptSuppression.*` and
  // `Autofill.Ai.PromptSuppressionWithCause.*`) as suppressed without
  // displaying any bubble or fetching Wallet upsert details. Returns true if
  // displaying an import bubble was initiated (either synchronously or
  // asynchronously after fetching Wallet upsert details).
  virtual bool MaybeImportForm(const FormStructure& form,
                               ukm::SourceId ukm_source_id,
                               bool allow_prompt);

 private:
  // Lazily initializes the strike database wrappers from
  // `client_->GetStrikeDatabase()` when not off the record.
  void EnsureStrikeDatabasesInitialized();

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

  // A raw reference to the client, which indirectly owns `this` and therefore
  // outlives it.
  const raw_ref<AutofillClient> client_;

  // A strike database for save prompts keyed by (entity_type_name, host).
  // Lazily initialized by `EnsureStrikeDatabasesInitialized()`; may be null.
  std::unique_ptr<AutofillAiSaveStrikeDatabaseByHost> save_strike_db_by_host_;

  // A strike database for save prompts keyed by (entity_type_name,
  // attribute_type_name_1, attribute_value_1, ...). Lazily initialized by
  // `EnsureStrikeDatabasesInitialized()`; may be null.
  std::unique_ptr<AutofillAiSaveStrikeDatabaseByAttribute>
      save_strike_db_by_attribute_;

  // A strike database for update prompts keyed by the guid of the entity that
  // is to be updated. Lazily initialized by
  // `EnsureStrikeDatabasesInitialized()`; may be null.
  std::unique_ptr<AutofillAiUpdateStrikeDatabase> update_strike_db_;

  base::WeakPtrFactory<AutofillAiFormDataImporter> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_IMPORT_AUTOFILL_AI_AUTOFILL_AI_FORM_DATA_IMPORTER_H_
