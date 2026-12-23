// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/mandatory_reauth/android/mandatory_reauth_opt_in_view_android.h"

#include <jni.h>

#include <utility>

#include "base/notreached.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/mandatory_reauth/android/internal/jni/MandatoryReauthOptInBottomSheetViewBridge_jni.h"

namespace autofill {

std::unique_ptr<MandatoryReauthOptInViewAndroid>
MandatoryReauthOptInViewAndroid::CreateAndShow(
    content::WebContents* web_contents,
    MandatoryReauthBubbleController* controller) {
  std::unique_ptr<MandatoryReauthOptInViewAndroid> view =
      std::make_unique<MandatoryReauthOptInViewAndroid>();
  if (view->Show(web_contents, controller)) {
    return view;
  }

  return nullptr;
}

MandatoryReauthOptInViewAndroid::MandatoryReauthOptInViewAndroid() = default;

MandatoryReauthOptInViewAndroid::~MandatoryReauthOptInViewAndroid() = default;

bool MandatoryReauthOptInViewAndroid::Show(
    content::WebContents* web_contents,
    MandatoryReauthBubbleController* controller) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ui::ViewAndroid* view_android = web_contents->GetNativeView();
  if (!view_android) {
    return false;
  }
  ui::WindowAndroid* window_android = view_android->GetWindowAndroid();
  if (!window_android) {
    return false;
  }

  java_view_bridge_.Reset(MandatoryReauthOptInBottomSheetViewBridgeJni::create(
      env, window_android->GetJavaObject(),
      // ControllerBridge implements Component.Delegate; JNI mirrors are flat.
      controller->GetJavaControllerBridge()
          .As<JMandatoryReauthOptInBottomSheetComponent_Delegate>()));
  if (!java_view_bridge_) {
    return false;
  }

  return java_view_bridge_->show(env);
}

void MandatoryReauthOptInViewAndroid::Hide() {
  if (java_view_bridge_) {
    // Move `java_view_bridge_` to a local variable before calling into Java
    // because `close()` synchronously invokes `OnBubbleClosed()`, which resets
    // `view_android_` and destroys `this`.
    jni_zero::ScopedJavaGlobalRef<JMandatoryReauthOptInBottomSheetViewBridge>
        java_view_bridge = std::move(java_view_bridge_);
    java_view_bridge->close(jni_zero::AttachCurrentThread());
  }
}

bool MandatoryReauthOptInViewAndroid::IsMouseHovered() const {
  // This bubble is not managed by `autofill::BubbleManager`.
  NOTREACHED();
}

}  // namespace autofill

DEFINE_JNI(MandatoryReauthOptInBottomSheetViewBridge)
