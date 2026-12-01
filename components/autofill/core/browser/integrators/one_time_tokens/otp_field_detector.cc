// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_field_detector.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/form_cache_query_util.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"

namespace autofill {

namespace {

bool IsSameDomainOrHostAsMainFrame(const FormStructure& form,
                                   const FormFieldData& field) {
  return net::registry_controlled_domains::SameDomainOrHost(
      field.origin(), form.main_frame_origin(),
      net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
}

bool HasEligibleOtpFieldProperties(const FormStructure& form,
                                   const FormFieldData& field) {
  return field.is_focusable() && !field.IsPasswordInputElement() &&
         IsSameDomainOrHostAsMainFrame(form, field);
}

}  // namespace

// static
bool OtpFieldDetector::IsOtpField(const FormStructure& form,
                                  const AutofillField& field) {
  return field.Type().GetTypes().contains(ONE_TIME_CODE) &&
         HasEligibleOtpFieldProperties(form, field);
}

// static
bool OtpFieldDetector::IsOtpField(const FormStructure& form,
                                  const FormFieldData& field) {
  const AutofillField* autofill_field = form.GetFieldById(field.global_id());
  if (!autofill_field || !IsOtpField(form, *autofill_field)) {
    return false;
  }
  return field.is_focusable() && !field.IsPasswordInputElement() &&
         (field.origin() == autofill_field->origin() ||
          IsSameDomainOrHostAsMainFrame(form, field));
}

// static
bool OtpFieldDetector::IsOtpForm(const FormStructure& form) {
  bool has_otp_field = false;
  for (const std::unique_ptr<AutofillField>& f : form.fields()) {
    if (!f->Type().GetTypes().contains(ONE_TIME_CODE)) {
      continue;
    }
    if (!IsSameDomainOrHostAsMainFrame(form, *f)) {
      // TODO(crbug.com/441433533): Consider making this less strict by
      // introducing a field-level check in the manager instead of dropping
      // the entire form.
      return false;
    }
    if (!has_otp_field && IsOtpField(form, *f)) {
      has_otp_field = true;
    }
  }

  return has_otp_field;
}

OtpFieldDetector::OtpFieldDetector(AutofillClient* client) {
  if (client) {
    autofill_manager_observation_.Observe(client);
  }
}
OtpFieldDetector::~OtpFieldDetector() = default;

base::CallbackListSubscription
OtpFieldDetector::RegisterOtpFieldsDetectedCallback(
    OtpFieldDetector::OtpFieldsDetectedCallback callback) {
  return callback_list_otp_fields_detected_.Add(std::move(callback));
}

base::CallbackListSubscription
OtpFieldDetector::RegisterOtpFieldsSubmittedCallback(
    OtpFieldDetector::OtpFieldsSubmittedCallback callback) {
  return callback_list_otp_fields_submitted_.Add(std::move(callback));
}

bool OtpFieldDetector::IsOtpFieldPresent() const {
  return !forms_with_otps_.empty();
}

void OtpFieldDetector::OnFieldTypesDetermined(AutofillManager& manager,
                                              FormGlobalId form,
                                              FieldTypeSource source,
                                              bool small_forms_were_parsed) {
  if (!IsActiveNonEmbeddedDriver(manager.driver())) {
    RemoveFormAndNotifyIfNecessary(form);
    return;
  }
  const FormStructure* form_structure = manager.FindCachedFormById(form);
  if (form_structure && IsOtpForm(*form_structure)) {
    AddFormAndNotifyIfNecessary(form);
  } else {
    RemoveFormAndNotifyIfNecessary(form);
  }
}

void OtpFieldDetector::OnAfterFormsSeen(
    AutofillManager& manager,
    base::span<const FormGlobalId> updated_forms,
    base::span<const FormGlobalId> removed_forms) {
  for (const FormGlobalId form : removed_forms) {
    RemoveFormAndNotifyIfNecessary(form);
  }
}

void OtpFieldDetector::OnAutofillManagerStateChanged(
    AutofillManager& manager,
    AutofillDriver::LifecycleState old_state,
    AutofillDriver::LifecycleState new_state) {
  if (new_state != AutofillDriver::LifecycleState::kActive ||
      !IsActiveNonEmbeddedDriver(manager.driver())) {
    if (forms_with_otps_.empty()) {
      return;
    }
    // `AutofillManager::OnFormsSeen()` erases removed forms from the cache
    // synchronously before asynchronous parsing invokes `OnAfterFormsSeen()`.
    // Remove both cached forms owned by `manager` and any uncached forms in
    // `forms_with_otps_` matching `manager`'s frame token.
    manager.ForEachCachedForm([&](const FormStructure& form) {
      forms_with_otps_.erase(form.global_id());
    });
    if (const LocalFrameToken frame_token = manager.driver().GetFrameToken();
        !frame_token.is_empty()) {
      base::EraseIf(forms_with_otps_, [&](const FormGlobalId& form_id) {
        return form_id.frame_token == frame_token;
      });
    }
    if (forms_with_otps_.empty()) {
      callback_list_otp_fields_submitted_.Notify();
    }
  } else {
    manager.ForEachCachedForm([&](const FormStructure& form) {
      if (IsOtpForm(form)) {
        AddFormAndNotifyIfNecessary(form.global_id());
      }
    });
  }
}

void OtpFieldDetector::OnAfterFormSubmitted(AutofillManager& manager,
                                            const FormData& form) {
  RemoveFormAndNotifyIfNecessary(form.global_id());
}

void OtpFieldDetector::AddFormAndNotifyIfNecessary(FormGlobalId form_id) {
  // Memorize the state of `forms_with_otps_` before the update, then perform
  // the update and only then notify the callbacks to ensure that
  // `IsOtpFieldPresent()` returns the correct answer when called by
  // a notified callback.
  const bool was_empty = forms_with_otps_.empty();
  forms_with_otps_.insert(form_id);
  if (was_empty) {
    callback_list_otp_fields_detected_.Notify();
  }
}

void OtpFieldDetector::RemoveFormAndNotifyIfNecessary(FormGlobalId form_id) {
  if (!forms_with_otps_.contains(form_id)) {
    return;
  }
  forms_with_otps_.erase(form_id);
  if (forms_with_otps_.empty()) {
    callback_list_otp_fields_submitted_.Notify();
  }
}

}  // namespace autofill
