// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_IMPORT_AUTOFILL_AI_MOCK_AUTOFILL_AI_FORM_DATA_IMPORTER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_IMPORT_AUTOFILL_AI_MOCK_AUTOFILL_AI_FORM_DATA_IMPORTER_H_

#include "components/autofill/core/browser/form_import/autofill_ai/autofill_ai_form_data_importer.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace autofill {

class AutofillClient;
class FormStructure;

class MockAutofillAiFormDataImporter : public AutofillAiFormDataImporter {
 public:
  explicit MockAutofillAiFormDataImporter(AutofillClient* client);
  ~MockAutofillAiFormDataImporter() override;

  MOCK_METHOD(bool,
              MaybeImportForm,
              (const FormStructure&, ukm::SourceId, bool),
              (override));
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_IMPORT_AUTOFILL_AI_MOCK_AUTOFILL_AI_FORM_DATA_IMPORTER_H_
