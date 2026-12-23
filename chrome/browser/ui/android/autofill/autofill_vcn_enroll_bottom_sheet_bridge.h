// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_VCN_ENROLL_BOTTOM_SHEET_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_VCN_ENROLL_BOTTOM_SHEET_BRIDGE_H_

#include <memory>

#include "chrome/android/chrome_jni_headers/AutofillVcnEnrollBottomSheetBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace autofill {

class AutofillVirtualCardEnrollmentBottomSheetDelegateMobile;

// Bridge for the virtual card enrollment bottom sheet on Android.
class AutofillVCNEnrollBottomSheetBridge {
 public:
  AutofillVCNEnrollBottomSheetBridge();

  AutofillVCNEnrollBottomSheetBridge(
      const AutofillVCNEnrollBottomSheetBridge&) = delete;
  AutofillVCNEnrollBottomSheetBridge& operator=(
      const AutofillVCNEnrollBottomSheetBridge&) = delete;

  virtual ~AutofillVCNEnrollBottomSheetBridge();

  // Requests to show the virtual card enrollment bottom sheet.
  // Returns true if the bottom sheet was shown.
  bool RequestShowContent(
      content::WebContents* web_contents,
      std::unique_ptr<AutofillVirtualCardEnrollmentBottomSheetDelegateMobile>
          delegate);

  // Hides the virtual card enrollment bottom sheet.
  virtual void Hide();

  void OnAccept();
  void OnCancel();
  void OnDismiss();
  void RecordLinkClickMetric(int link_type);

 private:
  jni_zero::ScopedJavaGlobalRef<JAutofillVcnEnrollBottomSheetBridge>
      java_bridge_;
  std::unique_ptr<AutofillVirtualCardEnrollmentBottomSheetDelegateMobile>
      delegate_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_VCN_ENROLL_BOTTOM_SHEET_BRIDGE_H_
