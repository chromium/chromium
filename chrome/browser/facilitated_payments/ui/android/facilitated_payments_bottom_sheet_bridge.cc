// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/facilitated_payments/ui/android/facilitated_payments_bottom_sheet_bridge.h"

#include <jni.h>

#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/containers/span.h"
#include "chrome/browser/autofill/android/personal_data_manager_android.h"
#include "chrome/browser/facilitated_payments/ui/android/facilitated_payments_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "components/autofill/core/browser/data_model/payments/bank_account.h"
#include "components/autofill/core/browser/data_model/payments/ewallet.h"
#include "components/facilitated_payments/android/facilitated_payments_app_info_list_android.h"
#include "components/facilitated_payments/core/browser/facilitated_payments_app_info_list.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/facilitated_payments/ui/android/internal/jni/FacilitatedPaymentsPaymentMethodsViewBridge_jni.h"

namespace payments::facilitated {

FacilitatedPaymentsBottomSheetBridge::FacilitatedPaymentsBottomSheetBridge(
    content::WebContents* web_contents,
    FacilitatedPaymentsController* controller)
    : web_contents_(web_contents->GetWeakPtr()), controller_(controller) {}

FacilitatedPaymentsBottomSheetBridge::~FacilitatedPaymentsBottomSheetBridge() =
    default;

bool FacilitatedPaymentsBottomSheetBridge::IsInLandscapeMode() {
  if (!GetJavaBridge()) {
    return false;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  return GetJavaBridge()->isInLandscapeMode(env);
}

void FacilitatedPaymentsBottomSheetBridge::RequestShowContent(
    base::span<const autofill::BankAccount> bank_account_suggestions) {
  if (!GetJavaBridge()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::vector<jni_zero::ScopedJavaLocalRef<JBankAccount>> bank_accounts_array;
  bank_accounts_array.reserve(bank_account_suggestions.size());
  for (const autofill::BankAccount& bank_account : bank_account_suggestions) {
    bank_accounts_array.push_back(
        autofill::PersonalDataManagerAndroid::CreateJavaBankAccountFromNative(
            env, bank_account));
  }
  GetJavaBridge()->requestShowContent(env, std::move(bank_accounts_array));
}

void FacilitatedPaymentsBottomSheetBridge::RequestShowContentForPaymentLink(
    base::span<const autofill::Ewallet> ewallet_suggestions,
    std::unique_ptr<FacilitatedPaymentsAppInfoList> app_suggestions) {
  if (!GetJavaBridge()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::vector<jni_zero::ScopedJavaLocalRef<JEwallet>> ewallet_vector;
  ewallet_vector.reserve(ewallet_suggestions.size());
  for (const autofill::Ewallet& ewallet : ewallet_suggestions) {
    ewallet_vector.push_back(
        autofill::CreateJavaEwalletFromNative(env, ewallet));
  }

  jni_zero::ScopedJavaLocalRef<JArray<JResolveInfo>> j_app_array;

  if (app_suggestions) {
    j_app_array = static_cast<FacilitatedPaymentsAppInfoListAndroid*>(
                      app_suggestions.get())
                      ->GetJavaArray();
  }

  GetJavaBridge()->requestShowContentForPaymentLink(
      env, std::move(ewallet_vector), j_app_array);
}

void FacilitatedPaymentsBottomSheetBridge::ShowProgressScreen(
    ProgressScreenType type) {
  if (!GetJavaBridge()) {
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaBridge()->showProgressScreen(env, static_cast<int>(type));
}

void FacilitatedPaymentsBottomSheetBridge::ShowErrorScreen() {
  if (!GetJavaBridge()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaBridge()->showErrorScreen(env);
}

void FacilitatedPaymentsBottomSheetBridge::Dismiss() {
  // If the Java bridge doesn't exist, the bottom sheet isn't open.
  if (!java_bridge_) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_bridge_->dismiss(env);
}

void FacilitatedPaymentsBottomSheetBridge::ShowPixAccountLinkingPrompt(
    int strike_count,
    const std::string& account_email) {
  if (!GetJavaBridge()) {
    return;
  }

  GetJavaBridge()->showPixAccountLinkingPrompt(jni_zero::AttachCurrentThread(),
                                               strike_count, account_email);
}

void FacilitatedPaymentsBottomSheetBridge::
    ShowPixAccountLinkingSuccessScreen() {
  if (!GetJavaBridge()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaBridge()->showPixAccountLinkingSuccessScreen(env);
}

bool FacilitatedPaymentsBottomSheetBridge::ShowAccountLinkingPrompt(
    const AccountLinkingParams& params) {
  if (!GetJavaBridge()) {
    return false;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();

  GetJavaBridge()->showAccountLinkingPrompt(
      env, static_cast<int>(params.fop_type), params.fop_display_name,
      params.strike_count);
  return true;
}

void FacilitatedPaymentsBottomSheetBridge::
    ShowAccountLinkingFailureNotification(FacilitatedPaymentsType fop_type) {
  if (!GetJavaBridge()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetJavaBridge()->showAccountLinkingFailureNotification(
      env, static_cast<int>(fop_type));
}

jni_zero::ScopedJavaLocalRef<JFacilitatedPaymentsPaymentMethodsViewBridge>
FacilitatedPaymentsBottomSheetBridge::GetJavaBridge() {
  if (!java_bridge_) {
    if (!web_contents_ || !web_contents_->GetNativeView() ||
        !web_contents_->GetNativeView()->GetWindowAndroid() ||
        !web_contents_->GetBrowserContext()) {
      return nullptr;
    }

    Profile* browser_profile =
        Profile::FromBrowserContext(web_contents_->GetBrowserContext());
    if (!browser_profile) {
      return nullptr;
    }

    // `FacilitatedPaymentsPaymentMethodsControllerBridge` implements
    // `FacilitatedPaymentsPaymentMethodsComponent.Delegate`; JNI mirror types
    // have a flat hierarchy.
    jni_zero::ScopedJavaLocalRef<
        JFacilitatedPaymentsPaymentMethodsComponent_Delegate>
        java_controller =
            controller_->GetJavaObject()
                .As<JFacilitatedPaymentsPaymentMethodsComponent_Delegate>();
    if (!java_controller) {
      return nullptr;
    }

    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_bridge_.Reset(FacilitatedPaymentsPaymentMethodsViewBridgeJni::create(
        env, java_controller,
        web_contents_->GetTopLevelNativeWindow()->GetJavaObject(),
        browser_profile->GetJavaObject()));
  }
  return jni_zero::ScopedJavaLocalRef<
      JFacilitatedPaymentsPaymentMethodsViewBridge>(java_bridge_);
}

void FacilitatedPaymentsBottomSheetBridge::OnDismissed() {
  java_bridge_.Reset();
}

}  // namespace payments::facilitated

DEFINE_JNI(FacilitatedPaymentsPaymentMethodsViewBridge)
