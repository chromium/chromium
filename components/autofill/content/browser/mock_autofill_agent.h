// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CONTENT_BROWSER_MOCK_AUTOFILL_AGENT_H_
#define COMPONENTS_AUTOFILL_CONTENT_BROWSER_MOCK_AUTOFILL_AGENT_H_

#include <cstdint>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/core/common/form_data_predictions.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/unique_ids.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace autofill {

// Mocks the renderer's `mojom::AutofillAgent` of a frame. By default,
// `TriggerFormExtractionWithResponse()` replies `true`; tests set up the other
// replies they need.
//
// Call `BindForTesting(rfh)` to bind a frame's requests for the agent to this
// mock.
class MockAutofillAgent : public mojom::AutofillAgent {
 public:
  MockAutofillAgent();
  MockAutofillAgent(const MockAutofillAgent&) = delete;
  MockAutofillAgent& operator=(const MockAutofillAgent&) = delete;
  ~MockAutofillAgent() override;

  // Overrides `rfh`'s `mojom::AutofillAgent` binder to route requests to this
  // mock.
  void BindForTesting(content::RenderFrameHost& rfh);

  // Binds a frame's associated interface request to this mock.
  void BindPendingReceiver(mojo::ScopedInterfaceEndpointHandle handle);

  // mojom::AutofillAgent:
  MOCK_METHOD(void, ScrollFieldIntoView, (FieldRendererId), (override));
  MOCK_METHOD(void, TriggerFormExtraction, (bool), (override));
  MOCK_METHOD(void,
              TriggerFormExtractionWithResponse,
              (bool, TriggerFormExtractionWithResponseCallback),
              (override));
  MOCK_METHOD(void,
              ApplyFieldsAction,
              (mojom::FormActionType,
               mojom::ActionPersistence,
               const std::vector<FormFieldData::FillData>&,
               const FillId&,
               bool),
              (override));
  MOCK_METHOD(void,
              ApplyFieldAction,
              (mojom::FieldActionType,
               mojom::ActionPersistence,
               FieldRendererId,
               const std::u16string&),
              (override));
  MOCK_METHOD(void,
              ExtractFormWithField,
              (FieldRendererId, ExtractFormWithFieldCallback),
              (override));
  MOCK_METHOD(void,
              ExtractLabeledTextNodeValue,
              (const std::u16string&,
               const std::u16string&,
               uint32_t,
               ExtractLabeledTextNodeValueCallback),
              (override));
  MOCK_METHOD(void,
              FieldTypePredictionsAvailable,
              (const std::vector<FormDataPredictions>&),
              (override));
  MOCK_METHOD(void, ExposeDomNodeIds, (), (override));
  MOCK_METHOD(void, ClearPreviewedForm, (), (override));
  MOCK_METHOD(void,
              TriggerSuggestions,
              (FieldRendererId, mojom::AutofillSuggestionTriggerSource),
              (override));
  MOCK_METHOD(void,
              SetSuggestionAvailability,
              (FieldRendererId, mojom::AutofillSuggestionAvailability),
              (override));
  MOCK_METHOD(void,
              AcceptDataListSuggestion,
              (FieldRendererId, const std::u16string&),
              (override));
  MOCK_METHOD(void,
              PreviewPasswordSuggestion,
              (const std::u16string&, const std::u16string&),
              (override));
  MOCK_METHOD(void,
              PreviewPasswordGenerationSuggestion,
              (const std::u16string&),
              (override));
  MOCK_METHOD(void,
              GetPotentialLastFourCombinationsForStandaloneCvc,
              (GetPotentialLastFourCombinationsForStandaloneCvcCallback),
              (override));
  MOCK_METHOD(void,
              GetNonceForEmailVerification,
              (FieldRendererId, GetNonceForEmailVerificationCallback),
              (override));
  MOCK_METHOD(void,
              SendEmailVerificationToken,
              (FieldRendererId, const std::string&, const std::string&),
              (override));
  MOCK_METHOD(void,
              ObserveFieldVisibility,
              (FieldRendererId,
               mojo::PendingRemote<mojom::AutofillVisibilityObserver>),
              (override));

 private:
  mojo::AssociatedReceiverSet<mojom::AutofillAgent> receivers_;
  base::WeakPtrFactory<MockAutofillAgent> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CONTENT_BROWSER_MOCK_AUTOFILL_AGENT_H_
