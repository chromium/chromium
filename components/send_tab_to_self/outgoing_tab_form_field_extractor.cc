// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/send_tab_to_self/outgoing_tab_form_field_extractor.h"

#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <utility>

#include "base/check_is_test.h"
#include "base/strings/utf_ostream_operators.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_driver_factory.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/send_tab_to_self/proto_conversions.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace send_tab_to_self {

namespace {

enum class ExtractionResult {
  kSuccess,
  kCrossOrigin,
  kNoIdOrName,
  kEmptyValue,
  kNoUserInteraction,
  kSensitiveType,
};

void LogFieldExtraction(std::ostream* os,
                        const autofill::AutofillField& field,
                        ExtractionResult result) {
  if (!os) {
    return;
  }
  CHECK_IS_TEST();
  *os << "Field [id='" << field.id_attribute() << "', name='"
      << field.name_attribute() << "']: ";
  switch (result) {
    case ExtractionResult::kSuccess:
      *os << "EXTRACTED (value='" << field.value() << "')";
      break;
    case ExtractionResult::kCrossOrigin:
      *os << "REJECTED (cross-origin)";
      break;
    case ExtractionResult::kNoUserInteraction:
      *os << "REJECTED (no user interaction)";
      break;
    case ExtractionResult::kEmptyValue:
      *os << "REJECTED (empty value)";
      break;
    case ExtractionResult::kNoIdOrName:
      *os << "REJECTED (no id or name)";
      break;
    case ExtractionResult::kSensitiveType:
      *os << "REJECTED (sensitive type "
          << autofill::FormControlTypeToString(field.form_control_type())
          << ")";
      break;
  }
  *os << "\n";
}

ExtractionResult GetExtractionResult(const autofill::AutofillField& field,
                                     const url::Origin& origin) {
  if (field.origin() != origin) {
    return ExtractionResult::kCrossOrigin;
  }
  if (field.id_attribute().empty() && field.name_attribute().empty()) {
    return ExtractionResult::kNoIdOrName;
  }
  if (field.value().empty()) {
    return ExtractionResult::kEmptyValue;
  }
  if (!field.all_modifiers().contains_any(
          {autofill::FieldModifier::kUser,
           autofill::FieldModifier::kAutofill})) {
    return ExtractionResult::kNoUserInteraction;
  }
  if (IsSensitiveFieldType(field.form_control_type())) {
    return ExtractionResult::kSensitiveType;
  }
  return ExtractionResult::kSuccess;
}

// Converts an eligible `AutofillField` and its owning `FormStructure` into a
// `PageContext::FormField` with signatures and fillable Autofill types.
PageContext::FormField BuildExtractedFormField(
    const autofill::FormStructure& form,
    const autofill::AutofillField& field) {
  PageContext::FormField field_data;
  field_data.id_attribute = field.id_attribute();
  field_data.name_attribute = field.name_attribute();
  field_data.form_control_type = field.form_control_type();
  field_data.value = field.value();
  field_data.autofill_signature.form_signature = form.form_signature();
  field_data.autofill_signature.field_signature = field.GetFieldSignature();
  for (autofill::FieldType type : field.Type().GetTypes()) {
    std::optional<sync_pb::FormField_AutofillFieldType> proto_type =
        AutofillFieldTypeToProto(type);
    if (proto_type) {
      field_data.autofill_types.insert(*proto_type);
    }
  }
  return field_data;
}

// Appends eligible user- or Autofill-edited fields from all forms cached by
// `manager` whose field origin matches `origin` to `form_field_info`, writing
// per-field diagnostics to `os` when non-null.
void ExtractFieldsFromManager(autofill::AutofillManager& manager,
                              const url::Origin& origin,
                              std::ostream* os,
                              PageContext::FormFieldInfo& form_field_info) {
  manager.ForEachCachedForm([&](const autofill::FormStructure& form) {
    for (const std::unique_ptr<autofill::AutofillField>& field :
         form.fields()) {
      ExtractionResult result = GetExtractionResult(*field, origin);
      LogFieldExtraction(os, *field, result);
      if (result != ExtractionResult::kSuccess) {
        continue;
      }
      form_field_info.fields.push_back(BuildExtractedFormField(form, *field));
    }
  });
}

// Returns true if `driver` belongs to an active, non-embedded frame (excluding
// prerendered, BFCached, unloading, fenced-frame, and guest-view frames).
bool IsActiveNonEmbeddedDriver(const autofill::AutofillDriver& driver) {
  return !driver.IsEmbedded() && driver.IsActive() &&
         driver.GetLifecycleState() ==
             autofill::AutofillDriver::LifecycleState::kActive;
}

// Returns true if `shared_url` is valid and matches the primary main frame's
// last committed URL in `client`.
bool CanExtractForSharedUrl(const autofill::AutofillClient& client,
                            const GURL& shared_url) {
  return shared_url.is_valid() &&
         client.GetLastCommittedPrimaryMainFrameURL() == shared_url;
}

// Shared implementation for `ExtractOutgoingTabFormFields` and
// `ExtractOutgoingTabFormFieldsForTesting` that validates `shared_url` and
// collects matching fields across all active, non-embedded drivers in `client`.
PageContext::FormFieldInfo ExtractOutgoingTabFormFieldsInternal(
    autofill::AutofillClient& client,
    const GURL& shared_url,
    std::ostream* os) {
  if (!CanExtractForSharedUrl(client, shared_url)) {
    return PageContext::FormFieldInfo();
  }

  const url::Origin main_frame_origin =
      client.GetLastCommittedPrimaryMainFrameOrigin();
  PageContext::FormFieldInfo form_field_info;
  for (autofill::AutofillDriver* driver :
       client.GetAutofillDriverFactory().GetExistingDrivers()) {
    if (!IsActiveNonEmbeddedDriver(*driver)) {
      continue;
    }
    ExtractFieldsFromManager(driver->GetAutofillManager(), main_frame_origin,
                             os, form_field_info);
  }
  return form_field_info;
}

}  // namespace

PageContext::FormFieldInfo ExtractOutgoingTabFormFields(
    autofill::AutofillClient& client,
    const GURL& shared_url) {
  return ExtractOutgoingTabFormFieldsInternal(client, shared_url,
                                              /*os=*/nullptr);
}

PageContext::FormFieldInfo ExtractOutgoingTabFormFieldsForTesting(  // IN-TEST
    autofill::AutofillClient& client,
    const GURL& shared_url,
    std::ostream& os) {
  return ExtractOutgoingTabFormFieldsInternal(client, shared_url, &os);
}

}  // namespace send_tab_to_self
