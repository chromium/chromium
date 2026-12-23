// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FACILITATED_PAYMENTS_UI_ANDROID_FACILITATED_PAYMENTS_BOTTOM_SHEET_BRIDGE_H_
#define CHROME_BROWSER_FACILITATED_PAYMENTS_UI_ANDROID_FACILITATED_PAYMENTS_BOTTOM_SHEET_BRIDGE_H_

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/facilitated_payments/ui/android/internal/jni/FacilitatedPaymentsPaymentMethodsViewBridge_shared_jni.h"
#include "components/autofill/core/browser/data_model/payments/bank_account.h"
#include "components/autofill/core/browser/data_model/payments/ewallet.h"
#include "components/facilitated_payments/core/browser/account_linking_params.h"
#include "components/facilitated_payments/core/browser/facilitated_payments_app_info_list.h"
#include "components/facilitated_payments/core/utils/facilitated_payments_ui_utils.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

class FacilitatedPaymentsController;

namespace content {
class WebContents;
}  // namespace content

namespace payments::facilitated {

// Bridge class providing an entry point to trigger the facilitated payments
// bottom sheet on Android.
class FacilitatedPaymentsBottomSheetBridge {
 public:
  FacilitatedPaymentsBottomSheetBridge(
      content::WebContents* web_contents,
      FacilitatedPaymentsController* controller);

  FacilitatedPaymentsBottomSheetBridge(
      const FacilitatedPaymentsBottomSheetBridge&) = delete;
  FacilitatedPaymentsBottomSheetBridge& operator=(
      const FacilitatedPaymentsBottomSheetBridge&) = delete;

  virtual ~FacilitatedPaymentsBottomSheetBridge();

  // Returns true if the device is being used in the landscape mode.
  virtual bool IsInLandscapeMode();

  // Show the payment prompt containing user's `bank_account_suggestions`.
  virtual void RequestShowContent(
      base::span<const autofill::BankAccount> bank_account_suggestions);

  // Show the payment prompt containing user's `ewallet_suggestions` and
  // `app_suggestions`.
  virtual void RequestShowContentForPaymentLink(
      base::span<const autofill::Ewallet> ewallet_suggestions,
      std::unique_ptr<FacilitatedPaymentsAppInfoList> app_suggestions);

  // Triggers showing the progress screen. Virtual for overriding in tests.
  virtual void ShowProgressScreen(ProgressScreenType type);

  // Triggers showing the error screen. Virtual for overriding in tests.
  virtual void ShowErrorScreen();

  // Triggers showing the Pix account linking prompt. Virtual for overriding in
  // tests.
  virtual void ShowPixAccountLinkingPrompt(int strike_count,
                                           const std::string& account_email);

  // Triggers showing the Pix account linking success screen. Virtual for
  // overriding in tests.
  virtual void ShowPixAccountLinkingSuccessScreen();

  // Triggers showing the account linking prompt for the given params.
  // Returns true if the prompt is successfully shown. Virtual for overriding in
  // tests.
  virtual bool ShowAccountLinkingPrompt(const AccountLinkingParams& params);

  // Triggers showing the account linking failure notification. Virtual for
  // overriding in tests.
  virtual void ShowAccountLinkingFailureNotification(
      FacilitatedPaymentsType fop_type);

  // Closes the bottom sheet. Virtual for overriding in tests.
  virtual void Dismiss();

  // Called whenever the surface gets hidden (regardless of the cause). Virtual
  // for testing.
  virtual void OnDismissed();

 private:
  // Lazily initializes and returns `java_bridge_`;
  jni_zero::ScopedJavaLocalRef<JFacilitatedPaymentsPaymentMethodsViewBridge>
  GetJavaBridge();

  base::WeakPtr<content::WebContents> web_contents_;
  // Owner.
  raw_ptr<FacilitatedPaymentsController> controller_;
  // The corresponding Java FacilitatedPaymentsPaymentMethodsViewBridge. This
  // bridge is used to pass info and commands from native side to Java side for
  // showing UI prompts.
  jni_zero::ScopedJavaGlobalRef<JFacilitatedPaymentsPaymentMethodsViewBridge>
      java_bridge_;
};

}  // namespace payments::facilitated

#endif  // CHROME_BROWSER_FACILITATED_PAYMENTS_UI_ANDROID_FACILITATED_PAYMENTS_BOTTOM_SHEET_BRIDGE_H_
