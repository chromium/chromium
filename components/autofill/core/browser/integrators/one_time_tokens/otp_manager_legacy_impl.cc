// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_manager_legacy_impl.h"

#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/form_cache_query_util.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_field_detector.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_metrics_tracker.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_phish_guard_delegate.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/common/autofill_internals/log_message.h"
#include "components/autofill/core/common/autofill_internals/logging_scope.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/logging/log_buffer.h"
#include "components/autofill/core/common/logging/log_macros.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "components/one_time_tokens/core/browser/one_time_token_type.h"
#include "components/one_time_tokens/core/browser/sms_otp_service.h"
#include "components/one_time_tokens/core/browser/util/expiring_subscription.h"
#include "components/one_time_tokens/core/common/one_time_token_switches.h"

using one_time_tokens::OneTimeToken;
using one_time_tokens::OneTimeTokenRetrievalError;
using one_time_tokens::OneTimeTokenType;
using one_time_tokens::SmsOtpService;

namespace autofill {

namespace {

std::string GetMockOtpValue() {
  return base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
      one_time_tokens::switches::kMockOtpValue);
}

}  // namespace

OtpManagerLegacyImpl::OtpManagerLegacyImpl(BrowserAutofillManager& owner,
                                           SmsOtpService* sms_otp_service)
    : owner_(owner), sms_otp_service_(sms_otp_service) {
  autofill_manager_observation_.Observe(&owner);
}

OtpManagerLegacyImpl::~OtpManagerLegacyImpl() {
  if (last_pending_get_suggestions_callback_) {
    std::move(last_pending_get_suggestions_callback_).Run({});
  }
}

void OtpManagerLegacyImpl::GetOtpSuggestions(
    const FormStructure& form,
    const FormFieldData& field,
    OtpManagerLegacyImpl::GetOtpSuggestionsCallback callback) {
  // Reject ineligible fields, inactive/embedded contexts, or non-OTP forms.
  if (!sms_otp_service_ || !IsActiveNonEmbeddedDriver(owner_->driver()) ||
      !OtpFieldDetector::IsOtpField(form, field) ||
      !OtpFieldDetector::IsOtpForm(form)) {
    std::move(callback).Run({});
    return;
  }

  std::string mock_otp = GetMockOtpValue();
  if (!mock_otp.empty()) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens
        << "Using mock OTP value from command line switch.";
    std::move(callback).Run(
        {OneTimeToken(OneTimeTokenType::kSmsOtp, std::move(mock_otp),
                      base::TimeTicks::Now())});
    return;
  }

  if (last_pending_get_suggestions_callback_) {
    std::move(last_pending_get_suggestions_callback_).Run({});
  }
  last_pending_frame_token_ = field.host_frame();
  last_pending_get_suggestions_callback_ = std::move(callback);

  // This queries OTPs from the backend and calls `OnOneTimeTokenReceived` to
  // deliver the OTP to `last_pending_get_suggestions_callback_`.
  GetRecentOtpsAndRenewSubscription();
}

void OtpManagerLegacyImpl::GetRecentOtpsAndRenewSubscription() {
  CHECK(sms_otp_service_);

  // This may call OnOneTimeTokenReceived() zero times, but ...
  sms_otp_service_->GetRecentOneTimeTokens(
      base::BindRepeating(&OtpManagerLegacyImpl::OnOneTimeTokenReceived,
                          weak_ptr_factory_.GetWeakPtr()));

  // ... this guarantees at least one call of OnOneTimeTokenReceived().
  if (sms_otp_subscription_.IsAlive()) {
    sms_otp_subscription_.SetExpirationTime(base::Time::Now() +
                                            kSmsOtpSubscriptionDuration);
  } else {
    sms_otp_subscription_ = sms_otp_service_->Subscribe(
        base::Time::Now() + kSmsOtpSubscriptionDuration,
        /*callback=*/
        base::BindRepeating(&OtpManagerLegacyImpl::OnOneTimeTokenReceived,
                            weak_ptr_factory_.GetWeakPtr()),
        /*expiration_callback=*/
        base::BindOnce(
            [](base::WeakPtr<OtpManagerLegacyImpl> self) {
              if (!self) {
                return;
              }
              CHECK(!self->sms_otp_subscription_.IsAlive());
              self->OnOneTimeTokenReceived(base::unexpected(
                  OneTimeTokenRetrievalError::kSubscriptionExpired));
            },
            weak_ptr_factory_.GetWeakPtr()));
  }
}

void OtpManagerLegacyImpl::CancelPendingGetSuggestionsCallbackAsync() {
  if (!last_pending_get_suggestions_callback_) {
    return;
  }
  // Post the callback asynchronously to prevent re-entrancy when notifying
  // `Observer::OnAfterAskForValuesToFill` from inside an
  // `AutofillManager::Observer` notification loop.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(last_pending_get_suggestions_callback_),
                     std::vector<OneTimeToken>{}));
}

void OtpManagerLegacyImpl::OnFieldTypesDetermined(
    AutofillManager& manager,
    FormGlobalId form_id,
    AutofillManager::Observer::FieldTypeSource source,
    bool small_forms_were_parsed) {
  // On non-Android platforms and in tests the backend may be not initialized.
  // Furthermore, do not retrieve or subscribe to OTPs for embedded or inactive
  // frames (such as fenced frames, GuestViews, BFCache, or prerender).
  if (!sms_otp_service_ || !IsActiveNonEmbeddedDriver(manager.driver())) {
    return;
  }

  const FormStructure* form = owner_->FindCachedFormById(form_id);
  if (!form || !OtpFieldDetector::IsOtpForm(*form)) {
    return;
  }

  if (!GetMockOtpValue().empty()) {
    return;
  }

  std::vector<FieldGlobalId> otp_field_ids;
  for (const auto& field : form->fields()) {
    if (OtpFieldDetector::IsOtpField(*form, *field)) {
      otp_field_ids.push_back(field->global_id());
    }
  }

  LOG_AF(owner_->client().GetCurrentLogManager())
      << LoggingScope::kOneTimeTokens << "OTP field detected in web form."
      << Br{} << "Form ID: " << form_id;

  if (OtpMetricsTracker* tracker = owner_->client().GetOtpMetricsTracker()) {
    tracker->OnOtpFieldDetected(form_id, std::move(otp_field_ids), *owner_);
  }

  GetRecentOtpsAndRenewSubscription();
}

// This is a workaround to prevent the Keyboard Accessory from popping up when
// an OTP arrives and the keyboard is hidden.
// TODO(crbug.com/451991285): Remove this method once we switch to using
// observers instead of delaying the callback.
void OtpManagerLegacyImpl::OnBeforeFocusOnFormField(AutofillManager& manager,
                                                    FormGlobalId form,
                                                    FieldGlobalId field) {
  CancelPendingGetSuggestionsCallbackAsync();
}

// This is a workaround to prevent the Keyboard Accessory from popping up when
// an OTP arrives and the keyboard is hidden.
// TODO(crbug.com/451991285): Remove this method once we switch to using
// observers instead of delaying the callback.
void OtpManagerLegacyImpl::OnBeforeFocusOnNonFormField(
    AutofillManager& manager) {
  CancelPendingGetSuggestionsCallbackAsync();
}

void OtpManagerLegacyImpl::OnAutofillManagerStateChanged(
    AutofillManager& manager,
    AutofillDriver::LifecycleState old_state,
    AutofillDriver::LifecycleState new_state) {
  if (!sms_otp_service_) {
    return;
  }
  if (new_state != AutofillDriver::LifecycleState::kActive ||
      !IsActiveNonEmbeddedDriver(manager.driver())) {
    sms_otp_subscription_.Cancel();
    weak_ptr_factory_.InvalidateWeakPtrs();
    last_pending_frame_token_ = LocalFrameToken();
    CancelPendingGetSuggestionsCallbackAsync();
    return;
  }
  if (GetMockOtpValue().empty() && HasOtpForm(*owner_)) {
    GetRecentOtpsAndRenewSubscription();
  }
}

void OtpManagerLegacyImpl::OnOneTimeTokenReceived(
    base::expected<OneTimeToken, OneTimeTokenRetrievalError> token_or_error) {
  if (!last_pending_get_suggestions_callback_) {
    return;
  }

  // If `token_or_error` holds an error or the frame is no longer active, run
  // the callback with empty suggestions.
  if (!token_or_error.has_value() ||
      !IsActiveNonEmbeddedDriver(owner_->driver())) {
    std::move(last_pending_get_suggestions_callback_).Run({});
    return;
  }

  OneTimeToken& token = *token_or_error;
  // `GmailOtpBackend` may be rolled out independently of
  // `kAutofillShowGmailOtpSuggestions` (e.g., for Actor or pre-launch metrics),
  // in which case `GetRecentOneTimeTokens()` can emit cached Gmail tokens.
  // Ignore them in the legacy SMS-only manager.
  if (token.type() == OneTimeTokenType::kGmail) {
    return;
  }

  if (!token.value().empty()) {
    owner_->GetOtpFormEventLogger().OnOtpAvailable();
  }

  base::OnceCallback<void(OneTimeTokensPhishGuardVerdict)> show_suggestions =
      base::BindOnce(&OtpManagerLegacyImpl::MaybeShowOtpSuggestionsForSms,
                     weak_ptr_factory_.GetWeakPtr(), std::move(token),
                     last_pending_frame_token_);

  // We run PhishGuard check to make sure OTPs are not shown to users on
  // potential phishing sites.
  if (OtpPhishGuardDelegate* delegate =
          owner_->client().GetOtpPhishGuardDelegate()) {
    base::TimeTicks start_time = base::TimeTicks::Now();
    base::UmaHistogramBoolean(
        "Autofill.OneTimeTokens.PhishGuard.CheckPerformed", true);
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens
        << "PhishGuard check initiated for OTP token delivery.";
    delegate->StartOtpPhishGuardCheck(
        last_pending_frame_token_,
        base::BindOnce(
            [](base::WeakPtr<OtpManagerLegacyImpl> self,
               base::OnceCallback<void(OneTimeTokensPhishGuardVerdict)>
                   show_suggestions,
               base::TimeTicks start_time,
               OneTimeTokensPhishGuardVerdict verdict) {
              CHECK(verdict != OneTimeTokensPhishGuardVerdict::kUnknown &&
                    verdict != OneTimeTokensPhishGuardVerdict::kTimedOut);
              if (!self) {
                return;
              }
              base::UmaHistogramTimes(
                  "Autofill.OneTimeTokens.PhishGuard.Latency",
                  base::TimeTicks::Now() - start_time);
              std::move(show_suggestions).Run(verdict);
            },
            weak_ptr_factory_.GetWeakPtr(), std::move(show_suggestions),
            start_time));
  } else {
    base::UmaHistogramBoolean(
        "Autofill.OneTimeTokens.PhishGuard.CheckPerformed", false);
    std::move(show_suggestions).Run(OneTimeTokensPhishGuardVerdict::kUnknown);
  }
}

void OtpManagerLegacyImpl::MaybeShowOtpSuggestionsForSms(
    OneTimeToken token,
    LocalFrameToken frame_token,
    OneTimeTokensPhishGuardVerdict verdict) {
  LOG_AF(owner_->client().GetCurrentLogManager())
      << LoggingScope::kOneTimeTokens
      << "PhishGuard check completed with verdict: "
      << OneTimeTokensPhishGuardVerdictToStringView(verdict);

  base::UmaHistogramEnumeration("Autofill.OneTimeTokens.PhishGuard.Verdict",
                                verdict);

  if (!last_pending_get_suggestions_callback_) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens
        << "No pending callback, skipping further processing.";
    return;
  }

  // If a new suggestion request was started for a different frame while this
  // PhishGuard check was in flight, ignore this stale result so we neither
  // deliver an OTP to an unverified frame nor cancel the new frame's pending
  // callback.
  if (last_pending_frame_token_ != frame_token) {
    return;
  }

  std::vector<OneTimeToken> suggestions;
  if (!token.value().empty()) {
    suggestions.push_back(std::move(token));
  }

  if (!IsActiveNonEmbeddedDriver(owner_->driver())) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens << LogMessage::kSuggestionSuppressed
        << "Reason: Frame is inactive.";
    suggestions.clear();
  } else if (IsOtpDeliveryBlocked()) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens << LogMessage::kSuggestionSuppressed
        << "Reason: OTP delivery is blocked due to the WebOTP API.";
    suggestions.clear();
  } else if (verdict == OneTimeTokensPhishGuardVerdict::kPhishing) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens << LogMessage::kSuggestionSuppressed
        << "Reason: PhishGuard verdict is phishing.";
    suggestions.clear();
  } else if (verdict == OneTimeTokensPhishGuardVerdict::kCheckFailed) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens << LogMessage::kSuggestionSuppressed
        << "Reason: PhishGuard check failed.";
    suggestions.clear();
  } else if (!suggestions.empty()) {
    LOG_AF(owner_->client().GetCurrentLogManager())
        << LoggingScope::kOneTimeTokens
        << "Delivering OTP suggestion to UI. Token length: "
        << suggestions[0].value().size() << " (value omitted for privacy).";
  }

  std::move(last_pending_get_suggestions_callback_).Run(std::move(suggestions));
}

bool OtpManagerLegacyImpl::IsOtpDeliveryBlocked() {
  return owner_->DocumentUsedWebOtp();
}

}  // namespace autofill
