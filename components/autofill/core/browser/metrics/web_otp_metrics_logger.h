// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_METRICS_WEB_OTP_METRICS_LOGGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_METRICS_WEB_OTP_METRICS_LOGGER_H_

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/common/unique_ids.h"

namespace autofill::autofill_metrics {

// Observes forms parsed by an `AutofillManager` and records WebOTP-related
// UMA and UKM metrics upon destruction (when the manager is reset or
// destroyed).
class WebOtpMetricsLogger final : public AutofillManager::Observer {
 public:
  explicit WebOtpMetricsLogger(AutofillManager& owner);
  WebOtpMetricsLogger(const WebOtpMetricsLogger&) = delete;
  WebOtpMetricsLogger& operator=(const WebOtpMetricsLogger&) = delete;
  ~WebOtpMetricsLogger() override;

  // AutofillManager::Observer:
  void OnFieldTypesDetermined(AutofillManager& manager,
                              FormGlobalId form_id,
                              AutofillManager::Observer::FieldTypeSource source,
                              bool small_forms_were_parsed) override;

 private:
  const raw_ref<AutofillManager> owner_;

  // Whether `owner_` has parsed any forms.
  bool has_parsed_forms_ = false;
  // Whether a field with `autocomplete="one-time-code"` has been observed.
  bool has_observed_one_time_code_field_ = false;
  // Whether a phone number field has been observed.
  bool has_observed_phone_number_field_ = false;

  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      autofill_manager_observation_{this};
};

}  // namespace autofill::autofill_metrics

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_METRICS_WEB_OTP_METRICS_LOGGER_H_
