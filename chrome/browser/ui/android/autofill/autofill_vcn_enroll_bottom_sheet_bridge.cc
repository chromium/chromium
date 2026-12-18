// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_vcn_enroll_bottom_sheet_bridge.h"

#include <utility>

#include "base/android/jni_string.h"
#include "chrome/browser/android/resource_mapper.h"
#include "components/autofill/android/payments/legal_message_line_android.h"
#include "components/autofill/core/browser/metrics/payments/virtual_card_enrollment_metrics.h"
#include "components/autofill/core/browser/payments/autofill_virtual_card_enrollment_bottom_sheet_delegate_mobile.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/AutofillVcnEnrollBottomSheetBridge_jni.h"

namespace autofill {

AutofillVCNEnrollBottomSheetBridge::AutofillVCNEnrollBottomSheetBridge()
    : java_bridge_(Java_AutofillVcnEnrollBottomSheetBridge_Constructor(
          jni_zero::AttachCurrentThread())) {}

AutofillVCNEnrollBottomSheetBridge::~AutofillVCNEnrollBottomSheetBridge() {
  Java_AutofillVcnEnrollBottomSheetBridge_hide(jni_zero::AttachCurrentThread(),
                                               java_bridge_);
}

bool AutofillVCNEnrollBottomSheetBridge::RequestShowContent(
    content::WebContents* web_contents,
    std::unique_ptr<AutofillVirtualCardEnrollmentBottomSheetDelegateMobile>
        delegate) {
  if (!web_contents) {
    return false;
  }

  jni_zero::ScopedJavaLocalRef<jobject> java_web_contents =
      web_contents->GetJavaWebContents();
  if (!java_web_contents) {
    return false;
  }

  delegate_ = std::move(delegate);

  JNIEnv* env = jni_zero::AttachCurrentThread();

  return Java_AutofillVcnEnrollBottomSheetBridge_requestShowContent(
      env, java_bridge_, jni_zero::MakeRaw(this), java_web_contents,
      delegate_->GetMessageText(), delegate_->GetDescriptionText(),
      delegate_->GetLearnMoreLinkText(),
      ResourceMapper::MapToJavaDrawableId(
          delegate_->GetNetworkIconResourceId()),
      delegate_->GetIssuerIconUrl(), delegate_->GetCardLabel(),
      delegate_->GetGoogleLegalMessage(), delegate_->GetIssuerLegalMessage(),
      delegate_->GetAcceptButtonLabel(), delegate_->GetCancelButtonLabel());
}

void AutofillVCNEnrollBottomSheetBridge::Hide() {
  Java_AutofillVcnEnrollBottomSheetBridge_hide(jni_zero::AttachCurrentThread(),
                                               java_bridge_);
}

void AutofillVCNEnrollBottomSheetBridge::OnAccept(JNIEnv* env) {
  delegate_->Accept();
}

void AutofillVCNEnrollBottomSheetBridge::OnCancel(JNIEnv* env) {
  delegate_->Cancel();
}

void AutofillVCNEnrollBottomSheetBridge::OnDismiss(JNIEnv* env) {
  delegate_->OnDismiss();
}

void AutofillVCNEnrollBottomSheetBridge::RecordLinkClickMetric(JNIEnv* env,
                                                               int link_type) {
  LogVirtualCardEnrollmentLinkClickedMetric(
      static_cast<VirtualCardEnrollmentLinkType>(link_type),
      delegate_->GetVirtualCardEnrollmentBubbleSource());
}

}  // namespace autofill

DEFINE_JNI(AutofillVcnEnrollBottomSheetBridge)
