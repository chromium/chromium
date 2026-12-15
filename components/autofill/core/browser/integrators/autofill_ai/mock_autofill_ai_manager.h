// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_MOCK_AUTOFILL_AI_MANAGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_MOCK_AUTOFILL_AI_MANAGER_H_

#include "base/containers/span.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace autofill {

class MockAutofillAiManager : public AutofillAiManager {
 public:
  MockAutofillAiManager(AutofillClient* client,
                        strike_database::StrikeDatabaseBase* strike_database);
  ~MockAutofillAiManager() override;

  MOCK_METHOD(std::vector<Suggestion>,
              GetSuggestions,
              (const FormStructure&, const FormFieldData&),
              (override));
  MOCK_METHOD(bool,
              OnFormSubmitted,
              (const FormStructure&, ukm::SourceId, bool),
              (override));
  MOCK_METHOD(bool,
              MaybeShowWalletReminderNotice,
              (const FormStructure&),
              (override));
  MOCK_METHOD(void,
              OnAutofillAiSuggestionsShown,
              (const FormStructure&,
               const AutofillField&,
               base::span<const Suggestion> shown_suggestions,
               const AutofillSuggestionDelegate::SuggestionUiMetadata&,
               ukm::SourceId,
               UpdateSuggestionsCallback),
              (override));
  MOCK_METHOD(void,
              OnDidFillSuggestion,
              (const EntityInstance&,
               const FormStructure&,
               const AutofillField&,
               base::span<const AutofillField* const>,
               ukm::SourceId),
              (override));
  MOCK_METHOD(void,
              OnEditedAutofilledField,
              (const FormStructure&, const AutofillField&, ukm::SourceId),
              (override));
  MOCK_METHOD(void,
              OnFieldTypesDetermined,
              (AutofillManager&, FormGlobalId, FieldTypeSource, bool),
              (override));
  MOCK_METHOD(void,
              OnAfterLoadedServerPredictions,
              (AutofillManager&, base::span<const FormGlobalId>),
              (override));
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_AUTOFILL_AI_MOCK_AUTOFILL_AI_MANAGER_H_
