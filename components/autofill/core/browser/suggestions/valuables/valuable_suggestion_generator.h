// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_SUGGESTIONS_VALUABLES_VALUABLE_SUGGESTION_GENERATOR_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_SUGGESTIONS_VALUABLES_VALUABLE_SUGGESTION_GENERATOR_H_

#include <vector>

#include "base/functional/bind_internal.h"
#include "base/functional/callback_forward.h"
#include "components/autofill/core/browser/data_quality/addresses/profile_token_quality.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/integrators/password_form_classification.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_generator.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"

namespace url {
class Origin;
}

namespace autofill {

class ValuablesDataManager;

// Generates loyalty card suggestions for the value of trigger `field` and the
// last committed primary main frame origin obtained from `client`. Loyalty
// cards are extracted from the `ValuablesDataManager` using `client`.
// TODO(crbug.com/409962888): Remove after new suggestion generation logic is
// launched.
std::vector<Suggestion> GetSuggestionsForLoyaltyCards(
    const FormData& form,
    const FormStructure* form_structure,
    const FormFieldData& field,
    const AutofillField* autofill_field,
    const PasswordFormClassification& password_form_classification,
    AutofillClient& client);

// Transforms standalone LoyaltyCard suggestions into suggestions suitable for
// merging with email suggestions. Note that `loyalty_card_suggestions` are the
// suggestions returned by `LoyaltyCardSuggestionGeneration` during the
// generation phase.
std::vector<Suggestion> CreateLoyaltyCardSuggestionsForMerge(
    std::vector<Suggestion> loyalty_card_suggestions);

// Creates loyalty card suggestions specifically for the merge with the email
// suggestions. We cannot use GetLoyaltyCardSuggestions() here because merging
// requires constructing the suggestions directly, rather than using the full
// LoyaltyCardSuggestionGenerator flow. Returns an empty vector if
// `main_frame_origin` is opaque or differs from `trigger_field_origin`.
// TODO(crbug.com/409962888): Remove after new suggestion generation logic is
// launched.
std::vector<Suggestion> CreateLoyaltyCardSuggestionsForMergeDeprecated(
    const ValuablesDataManager& valuables_manager,
    const url::Origin& main_frame_origin,
    const url::Origin& trigger_field_origin);

class LoyaltyCardSuggestionGenerator : public SuggestionGenerator {
 public:
  explicit LoyaltyCardSuggestionGenerator(
      const PasswordFormClassification& password_form_classification);
  ~LoyaltyCardSuggestionGenerator() override;

  // Note: `CreateLoyaltyCardSuggestionsForMerge()` depends on the structure of
  // the returned suggestions: only domain-affiliated, same-origin loyalty cards
  // are emitted as top-level `kLoyaltyCardEntry` suggestions (while
  // non-affiliated and cross-origin cards are only surfaced via
  // `kAllLoyaltyCardsEntry`).
  void GenerateSuggestions(
      const FormData& form,
      const FormFieldData& trigger_field,
      const FormStructure* form_structure,
      const AutofillField* trigger_autofill_field,
      AutofillClient& client,
      base::OnceCallback<void(ReturnedSuggestions)> callback) override;

  // Like SuggestionGenerator override, but takes a base::FunctionRef instead of
  // a base::OnceCallback. Calls that callback exactly once.
  void GenerateSuggestions(
      const FormData& form,
      const FormFieldData& trigger_field,
      const FormStructure* form_structure,
      const AutofillField* trigger_autofill_field,
      AutofillClient& client,
      base::FunctionRef<void(ReturnedSuggestions)> callback);

 private:
  // Contains the password form classification for which the generator is
  // currently building suggestions.
  PasswordFormClassification password_form_classification_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_SUGGESTIONS_VALUABLES_VALUABLE_SUGGESTION_GENERATOR_H_
