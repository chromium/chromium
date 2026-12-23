// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/android/advanced_protection_status_manager_test_util.h"

#include <jni.h>

#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/safe_browsing/android/test_support_jni/AdvancedProtectionStatusManagerTestUtil_jni.h"

namespace safe_browsing {

void SetAdvancedProtectionStateForTesting(
    bool is_advanced_protection_requested_by_os) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  AdvancedProtectionStatusManagerTestUtilJni::
      setOsAdvancedProtectionStateForTesting(
          env, is_advanced_protection_requested_by_os);
}

}  // namespace safe_browsing

DEFINE_JNI(AdvancedProtectionStatusManagerTestUtil)
