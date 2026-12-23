// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_MANDATORY_REAUTH_BUBBLE_CONTROLLER_IMPL_H_
#define CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_MANDATORY_REAUTH_BUBBLE_CONTROLLER_IMPL_H_

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/autofill/autofill_bubble_controller_base.h"
#include "chrome/browser/ui/autofill/payments/mandatory_reauth_bubble_controller.h"
#include "content/public/browser/web_contents_user_data.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/mandatory_reauth/android/internal/jni/MandatoryReauthOptInBottomSheetControllerBridge_shared_jni.h"
#include "chrome/browser/mandatory_reauth/android/mandatory_reauth_opt_in_view_android.h"  // nogncheck
#include "third_party/jni_zero/jni_zero.h"
#endif

namespace autofill {

class MandatoryReauthBubbleControllerImpl
    : public AutofillBubbleControllerBase,
      public MandatoryReauthBubbleController,
      public content::WebContentsUserData<MandatoryReauthBubbleControllerImpl> {
 public:
  MandatoryReauthBubbleControllerImpl(
      const MandatoryReauthBubbleControllerImpl&) = delete;
  MandatoryReauthBubbleControllerImpl& operator=(
      const MandatoryReauthBubbleControllerImpl&) = delete;
  ~MandatoryReauthBubbleControllerImpl() override;

  void SetupAndShowBubble(
      base::OnceClosure accept_mandatory_reauth_callback,
      base::OnceClosure cancel_mandatory_reauth_callback,
      base::RepeatingClosure close_mandatory_reauth_callback);
  void ReshowBubble();

  // MandatoryReauthBubbleController:
  std::u16string GetWindowTitle() const override;
  std::u16string GetAcceptButtonText() const override;
  std::u16string GetCancelButtonText() const override;
  std::u16string GetExplanationText() const override;
  void OnBubbleClosed(PaymentsUiClosedReason closed_reason) override;
#if BUILDFLAG(IS_ANDROID)
  void OnClosed(int32_t closed_reason);
#endif
  AutofillBubbleBase* GetBubbleView() override;
  bool IsIconVisible() override;
  MandatoryReauthBubbleType GetMandatoryReauthBubbleType() const override;

  // BubbleControllerBase:
  void OnBubbleDiscarded() override;
  bool CanBeReshown() const override;
  BubbleType GetBubbleType() const override;
  base::WeakPtr<BubbleControllerBase> GetBubbleControllerBaseWeakPtr() override;

 protected:
  explicit MandatoryReauthBubbleControllerImpl(
      content::WebContents* web_contents);

  // AutofillBubbleControllerBase:
#if !BUILDFLAG(IS_ANDROID)
  bool ShouldShowPageAction() override;
#endif  // !BUILDFLAG(IS_ANDROID)

 private:
  friend class content::WebContentsUserData<
      MandatoryReauthBubbleControllerImpl>;

  // AutofillBubbleControllerBase:
  AutofillBubbleBase* DoShowBubble() override;

  // Sets up the controller to show the mandatory re-authentication bubble. It
  // configures the callbacks for user actions (accept, cancel, close) and sets
  // the initial bubble type.
  void SetupBubble(base::OnceClosure accept_mandatory_reauth_callback,
                   base::OnceClosure cancel_mandatory_reauth_callback,
                   base::RepeatingClosure close_mandatory_reauth_callback);

  // Logs opt in metrics when the bubble is closed.
  void LogBubbleCloseOptInMetrics(PaymentsUiClosedReason reason);

  base::OnceClosure accept_mandatory_reauth_callback_;
  base::OnceClosure cancel_mandatory_reauth_callback_;
  base::RepeatingClosure close_mandatory_reauth_callback_;

  // The type of bubble currently displayed to the user.
  MandatoryReauthBubbleType current_bubble_type_ =
      MandatoryReauthBubbleType::kInactive;

#if BUILDFLAG(IS_ANDROID)
  // Handles Android view's lifecycle. The Desktop view is handled by the base
  // class `AutofillBubbleControllerBase`.
  std::unique_ptr<MandatoryReauthOptInViewAndroid> view_android_;

  // This class's corresponding Java object.
  jni_zero::ScopedJavaGlobalRef<
      JMandatoryReauthOptInBottomSheetControllerBridge>
      java_controller_bridge_;

  jni_zero::ScopedJavaLocalRef<JMandatoryReauthOptInBottomSheetControllerBridge>
  GetJavaControllerBridge() override;
#endif

  // Whether the bubble is shown after user interacted with omnibox icon.
  bool is_reshow_ = false;

  base::WeakPtrFactory<MandatoryReauthBubbleControllerImpl> weak_ptr_factory_{
      this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_MANDATORY_REAUTH_BUBBLE_CONTROLLER_IMPL_H_
