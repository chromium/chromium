// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/browser_main_loop.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/test/android/content_test_jni/UiThreadSchedulerTestUtils_jni.h"

namespace content {

static void JNI_UiThreadSchedulerTestUtils_PostBrowserMainLoopStartupTasks(
    JNIEnv* env,
    bool enabled) {
  BrowserMainLoop::EnableStartupTasks(enabled);
}

}  // namespace content

DEFINE_JNI(UiThreadSchedulerTestUtils)
