// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/hung_renderer/hung_renderer_dialog_bridge.h"

#include <jni.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/android/window_android.h"
#include "ui/gfx/android/java_bitmap.h"

class HungRendererDialogBridgeAndroid;

// Must come after headers and forward declarations used by @JniType.
#include "chrome/browser/ui/android/hung_renderer/jni_headers/HungRendererDialogBridge_jni.h"

class HungRendererDialogBridgeAndroid : public HungRendererDialogBridge {
 public:
  explicit HungRendererDialogBridgeAndroid(Delegate* delegate)
      : delegate_(CHECK_DEREF(delegate)) {}
  HungRendererDialogBridgeAndroid(const HungRendererDialogBridgeAndroid&) =
      delete;
  HungRendererDialogBridgeAndroid& operator=(
      const HungRendererDialogBridgeAndroid&) = delete;
  ~HungRendererDialogBridgeAndroid() override { Dismiss(); }

  // HungRendererDialogBridge:
  bool Show(ui::WindowAndroid* window_android,
            const std::u16string& title,
            const std::u16string& message,
            const std::u16string& wait_button_text,
            const std::u16string& exit_button_text,
            const std::vector<std::u16string>& page_titles,
            const std::vector<SkBitmap>& page_favicons) override {
    Dismiss();
    if (!window_android) {
      return false;
    }
    JNIEnv* env = base::android::AttachCurrentThread();
    base::android::ScopedJavaLocalRef<jobject> dialog =
        Java_HungRendererDialogBridge_show(
            env, window_android, jni_zero::MakeRaw(this), title, message,
            wait_button_text, exit_button_text, page_titles, page_favicons);
    if (dialog.is_null()) {
      return false;
    }
    java_dialog_.Reset(env, dialog);
    return true;
  }

  void Dismiss() override {
    if (java_dialog_.is_null()) {
      return;
    }
    JNIEnv* env = base::android::AttachCurrentThread();
    base::android::ScopedJavaGlobalRef<jobject> dialog =
        std::move(java_dialog_);
    Java_HungRendererDialogBridge_dismiss(env, dialog);
  }

  // JNI callbacks from HungRendererDialogBridge.java:
  void OnWait() { NotifyAndClear(&Delegate::OnWait); }
  void OnExitPages() { NotifyAndClear(&Delegate::OnExitPages); }
  void OnUserDismissed() { NotifyAndClear(&Delegate::OnUserDismissed); }
  void OnSystemDismissed() { NotifyAndClear(&Delegate::OnSystemDismissed); }

 private:
  void NotifyAndClear(void (Delegate::*callback)()) {
    java_dialog_.Reset();
    (delegate_.get().*callback)();
  }

  const raw_ref<Delegate> delegate_;
  base::android::ScopedJavaGlobalRef<jobject> java_dialog_;
};

// static
std::unique_ptr<HungRendererDialogBridge> HungRendererDialogBridge::Create(
    Delegate* delegate) {
  return std::make_unique<HungRendererDialogBridgeAndroid>(delegate);
}

DEFINE_JNI(HungRendererDialogBridge)
