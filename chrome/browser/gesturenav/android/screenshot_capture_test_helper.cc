// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/test/navigation_transition_test_utils.h"
#include "ui/gfx/android/java_bitmap.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/test_support_jni_headers/ScreenshotCaptureTestHelper_jni.h"

using jni_zero::JavaRef;

namespace {
jni_zero::ScopedJavaGlobalRef<JScreenshotCaptureTestHelper>
    java_handler_for_testing_;
}

namespace gesturenav {

void OnNavScreenshotAvailableForTesting(int nav_entry_index,
                                        const SkBitmap& bitmap,
                                        bool requested,
                                        SkBitmap& out_override_bitmap) {
  jni_zero::ScopedJavaLocalRef<JBitmap> override_bitmap =
      java_handler_for_testing_->onNavScreenshotAvailable(
          jni_zero::AttachCurrentThread(), nav_entry_index,
          bitmap.isNull() ? nullptr : gfx::ConvertToJavaBitmap(bitmap),
          requested);
  if (!override_bitmap.is_null()) {
    gfx::JavaBitmap java_bitmap(override_bitmap);
    SkBitmap skbitmap = gfx::CreateSkBitmapFromJavaBitmap(java_bitmap);
    out_override_bitmap = skbitmap;
  }
}

// ----------------------------------------------------------------------------
// Native JNI methods
// ----------------------------------------------------------------------------

static void JNI_ScreenshotCaptureTestHelper_SetNavScreenshotCallbackForTesting(
    JavaRef<JScreenshotCaptureTestHelper> jhandler) {
  java_handler_for_testing_.Reset(jhandler);
  content::NavigationTransitionTestUtils::SetNavScreenshotCallbackForTesting(
      base::BindRepeating(OnNavScreenshotAvailableForTesting));
}

}  // namespace gesturenav

DEFINE_JNI(ScreenshotCaptureTestHelper)
