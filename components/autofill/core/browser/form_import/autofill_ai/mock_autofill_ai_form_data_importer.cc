// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_import/autofill_ai/mock_autofill_ai_form_data_importer.h"

namespace autofill {

MockAutofillAiFormDataImporter::MockAutofillAiFormDataImporter(
    AutofillClient* client)
    : AutofillAiFormDataImporter(client) {}

MockAutofillAiFormDataImporter::~MockAutofillAiFormDataImporter() = default;

}  // namespace autofill
