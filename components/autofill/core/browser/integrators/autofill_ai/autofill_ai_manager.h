// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_AUTOFILL_AI_MANAGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_AUTOFILL_AI_MANAGER_H_

#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_logger.h"
#include "components/autofill/core/browser/network/autofill_ai/autofill_ai_personal_context_access_manager.h"
#include "components/autofill/core/browser/studies/hats_surveys_util.h"
#include "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#include "components/autofill/core/common/unique_ids.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace autofill {

class AutofillClient;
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

  explicit AutofillAiManager(AutofillClient* client);
  AutofillAiManager(const AutofillAiManager&) = delete;
  AutofillAiManager& operator=(const AutofillAiManager&) = delete;
  ~AutofillAiManager() override;

  // Generates AutofillAi suggestions.
  virtual std::vector<Suggestion> GetSuggestions(
      const FormStructure& form,
      const FormFieldData& trigger_field);

  // Records submission metrics for `form`.
  virtual void OnFormSubmitted(const FormStructure& form,
                               ukm::SourceId ukm_source_id);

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
                              FieldTypeSource source) override;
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
