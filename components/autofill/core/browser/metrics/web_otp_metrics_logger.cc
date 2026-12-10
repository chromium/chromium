// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/metrics/web_otp_metrics_logger.h"

#include <algorithm>
#include <memory>

#include "base/metrics/histogram_functions.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/common/html_field_types.h"
#include "components/autofill/core/common/unique_ids.h"

namespace autofill::autofill_metrics {

WebOtpMetricsLogger::WebOtpMetricsLogger(AutofillManager& owner)
    : owner_(owner) {
  autofill_manager_observation_.Observe(&owner);
}

WebOtpMetricsLogger::~WebOtpMetricsLogger() {
  if (has_parsed_forms_) {
    base::UmaHistogramBoolean("Autofill.WebOTP.OneTimeCode.FromAutocomplete",
                              has_observed_one_time_code_field_);
  }
#if !BUILDFLAG(IS_IOS)
  const bool used_web_otp = owner_->DocumentUsedWebOtp();
  // It's possible that a frame without any form uses WebOTP. E.g., a server
  // may send the verification code to a phone number that was collected
  // beforehand and uses the WebOTP API for authentication purpose without user
  // manually entering the code.
  if (has_parsed_forms_ || used_web_otp) {
    AutofillMetrics::LogWebOtpPhoneCollection(
        owner_->client().GetUkmRecorder(),
        owner_->driver().GetPageUkmSourceId(), has_observed_phone_number_field_,
        has_observed_one_time_code_field_, used_web_otp);
  }
#endif
}

void WebOtpMetricsLogger::OnFieldTypesDetermined(
    AutofillManager& manager,
    FormGlobalId form_id,
    AutofillManager::Observer::FieldTypeSource source,
    bool small_forms_were_parsed) {
  const FormStructure* form = manager.FindCachedFormById(form_id);
  if (!form) {
    return;
  }
  has_parsed_forms_ = true;
  if (!has_observed_phone_number_field_ &&
      data_util::ContainsPhone(data_util::DetermineGroups(*form))) {
    has_observed_phone_number_field_ = true;
  }
  if (!has_observed_one_time_code_field_ &&
      std::ranges::any_of(
          form->fields(), [](const std::unique_ptr<AutofillField>& field) {
            return field->html_type() == HtmlFieldType::kOneTimeCode;
          })) {
    has_observed_one_time_code_field_ = true;
  }
}

}  // namespace autofill::autofill_metrics
