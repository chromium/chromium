// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ONE_TIME_TOKENS_OTP_MANAGER_LEGACY_IMPL_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ONE_TIME_TOKENS_OTP_MANAGER_LEGACY_IMPL_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_manager_impl.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "components/one_time_tokens/core/browser/sms_otp_service.h"
#include "components/one_time_tokens/core/browser/util/expiring_subscription.h"

namespace autofill {

class BrowserAutofillManager;
class FormFieldData;
class FormStructure;

// This class triggers the fetching of SMS OTPs from `SmsOtpService` when
// `OnFieldTypesDetermined()` is notified about OTP fields, when
// `GetOtpSuggestions()` is requested, or when an inactive frame with cached OTP
// forms is reactivated (e.g. from the back-forward cache). Active
// subscriptions, in-flight callbacks, and pending suggestion callbacks are
// cancelled when the frame becomes inactive.
//
// One instance per frame, owned by the BrowserAutofillManager.
class OtpManagerLegacyImpl : public OtpManager,
                             public AutofillManager::Observer {
 public:
  OtpManagerLegacyImpl(BrowserAutofillManager& owner,
                       one_time_tokens::SmsOtpService* sms_otp_service);
  OtpManagerLegacyImpl(const OtpManagerLegacyImpl&) = delete;
  OtpManagerLegacyImpl& operator=(const OtpManagerLegacyImpl&) = delete;
  ~OtpManagerLegacyImpl() override;

  // OtpManager:
  // Queries recent OTPs from the backend and renews subscriptions for incoming
  // SMS OTPs.
  void GetOtpSuggestions(const FormStructure& form,
                         const FormFieldData& field,
                         GetOtpSuggestionsCallback callback) override;

  // AutofillManager::Observer:
  void OnFieldTypesDetermined(AutofillManager& manager,
                              FormGlobalId form,
                              AutofillManager::Observer::FieldTypeSource source,
                              bool small_forms_were_parsed) override;
  void OnBeforeFocusOnFormField(AutofillManager& manager,
                                FormGlobalId form,
                                FieldGlobalId field) override;
  void OnBeforeFocusOnNonFormField(AutofillManager& manager) override;
  void OnAutofillManagerStateChanged(
      AutofillManager& manager,
      AutofillDriver::LifecycleState old_state,
      AutofillDriver::LifecycleState new_state) override;

 private:
  friend class OtpManagerLegacyImplTestApi;

  // The duration for which `OtpManagerLegacyImpl` will wait for an incoming OTP
  // coming from an SMS message.
  static constexpr base::TimeDelta kSmsOtpSubscriptionDuration =
      base::Minutes(1);

  // Fetches recent OTPs and creates or renewes a subscription. Any OTPs
  // discovered in this process are reported to `OnOneTimeTokenReceived`.
  // This calls OnOneTimeTokenReceived() at least one time.
  void GetRecentOtpsAndRenewSubscription();

  // Asynchronously resolves `last_pending_get_suggestions_callback_` (if any)
  // with empty suggestions to avoid `AutofillManager::Observer` re-entrancy.
  void CancelPendingGetSuggestionsCallbackAsync();

  // TODO(crbug.com/415273270): Update UI (dropdown or keyboard accessory) when
  // a new token is received.
  void OnOneTimeTokenReceived(
      base::expected<one_time_tokens::OneTimeToken,
                     one_time_tokens::OneTimeTokenRetrievalError>
          token_or_error);

  // Evaluates the PhishGuard `verdict` (or `kUnknown` if no check was
  // performed) and delivers OTP suggestions for SMS.
  void MaybeShowOtpSuggestionsForSms(one_time_tokens::OneTimeToken token,
                                     LocalFrameToken frame_token,
                                     OneTimeTokensPhishGuardVerdict verdict);

  // Returns true if an OTP must not be delivered to the caller in an autofill
  // context, e.g., because the page called the WebOTP API.
  bool IsOtpDeliveryBlocked();

  // The owning BrowserAutofillManager.
  raw_ref<BrowserAutofillManager> owner_;

  // May be nullptr on platforms that don't support SMS OTP fetching.
  raw_ptr<one_time_tokens::SmsOtpService> sms_otp_service_ = nullptr;

  // Subscription to `SmsOtpService` for SMS OTPs.
  one_time_tokens::ExpiringSubscription sms_otp_subscription_;

  // Only the last call from the UI to generate suggestions is retained as such
  // a callback corresponds to the desire to show an autofill dropdown. A new
  // call to `GetOtpSuggestions()` invalidates the previous call.
  GetOtpSuggestionsCallback last_pending_get_suggestions_callback_;
  LocalFrameToken last_pending_frame_token_;

  base::ScopedObservation<BrowserAutofillManager, AutofillManager::Observer>
      autofill_manager_observation_{this};

  base::WeakPtrFactory<OtpManagerLegacyImpl> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_INTEGRATORS_ONE_TIME_TOKENS_OTP_MANAGER_LEGACY_IMPL_H_
