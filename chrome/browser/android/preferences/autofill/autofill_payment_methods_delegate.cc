// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/autofill/autofill_payment_methods_delegate.h"

#include <memory>
#include <optional>

#include "base/android/callback_android.h"
#include "base/check_deref.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/android/autofill/virtual_card_utils.h"
#include "chrome/browser/ui/autofill/risk_util.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/payments/multiple_request_payments_network_interface.h"
#include "components/autofill/core/browser/payments/payments_network_interface.h"
#include "components/autofill/core/browser/payments/virtual_card_enrollment_flow.h"
#include "components/autofill/core/browser/payments/virtual_card_enrollment_manager.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/AutofillPaymentMethodsDelegate_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;

namespace autofill {
namespace {
void RunVirtualCardEnrollmentUpdateResponseCallback(
    ScopedJavaGlobalRef<JCallback<JBoolean>> callback,
    payments::PaymentsAutofillClient::PaymentsRpcResult result) {
  base::android::RunBooleanCallbackAndroid(
      callback,
      result == payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess);
}

void RunVirtualCardEnrollmentFieldsLoadedCallback(
    JavaRef<JCallback<JVirtualCardEnrollmentFields>> j_callback,
    VirtualCardEnrollmentFields* virtual_card_enrollment_fields) {
  base::android::RunObjectCallbackAndroid(
      j_callback, jni_zero::ScopedJavaLocalRef<JVirtualCardEnrollmentFields>(
                      CreateVirtualCardEnrollmentFieldsJavaObject(
                          virtual_card_enrollment_fields)));
}
}  // namespace

AutofillPaymentMethodsDelegate::AutofillPaymentMethodsDelegate(Profile* profile)
    : profile_(CHECK_DEREF(profile)),
      payments_data_manager_(
          PersonalDataManagerFactory::GetForBrowserContext(profile)
              ->payments_data_manager()) {
  multiple_request_payments_network_interface_ =
      std::make_unique<payments::MultipleRequestPaymentsNetworkInterface>(
          profile->GetURLLoaderFactory(),
          *IdentityManagerFactory::GetForProfile(profile),
          profile->IsOffTheRecord());
  virtual_card_enrollment_manager_ =
      std::make_unique<VirtualCardEnrollmentManager>(
          &payments_data_manager_.get(),
          multiple_request_payments_network_interface_.get());
}

AutofillPaymentMethodsDelegate::~AutofillPaymentMethodsDelegate() = default;

// Initializes an instance of AutofillPaymentMethodsDelegate from the
// Java side.
static jni_zero::JniUniquePtr<AutofillPaymentMethodsDelegate>
JNI_AutofillPaymentMethodsDelegate_Init(JNIEnv* env, Profile* profile) {
  return jni_zero::MakeUnique<AutofillPaymentMethodsDelegate>(profile);
}

void AutofillPaymentMethodsDelegate::InitVirtualCardEnrollment(
    JNIEnv* env,
    int64_t instrument_id,
    JavaRef<jobject> jcallback) {
  const CreditCard* credit_card =
      payments_data_manager_->GetCreditCardByInstrumentId(instrument_id);
  virtual_card_enrollment_manager_->InitVirtualCardEnroll(
      *credit_card, VirtualCardEnrollmentSource::kSettingsPage,
      base::BindOnce(
          &RunVirtualCardEnrollmentFieldsLoadedCallback,
          ScopedJavaGlobalRef<JCallback<JVirtualCardEnrollmentFields>>(
              jcallback)),
      std::nullopt, profile_->GetPrefs(),
      base::BindOnce(&risk_util::LoadRiskDataHelper));
}

void AutofillPaymentMethodsDelegate::EnrollOfferedVirtualCard(
    JNIEnv* env,
    JavaRef<jobject> jcallback) {
  virtual_card_enrollment_manager_->Enroll(
      base::BindOnce(&RunVirtualCardEnrollmentUpdateResponseCallback,
                     ScopedJavaGlobalRef<JCallback<JBoolean>>(jcallback)));
}

void AutofillPaymentMethodsDelegate::UnenrollVirtualCard(
    JNIEnv* env,
    int64_t instrument_id,
    JavaRef<jobject> jcallback) {
  virtual_card_enrollment_manager_->Unenroll(
      instrument_id,
      base::BindOnce(&RunVirtualCardEnrollmentUpdateResponseCallback,
                     ScopedJavaGlobalRef<JCallback<JBoolean>>(jcallback)));
}

void AutofillPaymentMethodsDelegate::DeleteSavedCvcs(JNIEnv* env) {
  payments_data_manager_->ClearLocalCvcs();
  payments_data_manager_->ClearServerCvcs();
}
}  // namespace autofill

DEFINE_JNI(AutofillPaymentMethodsDelegate)
