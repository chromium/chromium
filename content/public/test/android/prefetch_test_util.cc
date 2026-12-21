// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/android/callback_android.h"
#include "content/browser/preloading/prefetch/prefetch_container.h"
#include "content/browser/preloading/prefetch/prefetch_service.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after headers that provide symbols used by @JniType.
#include "content/public/test/android/content_test_jni/PrefetchTestUtil_jni.h"

namespace content {

static void JNI_PrefetchTestUtil_WaitUntilPrefetchResponseCompleted(
    JNIEnv* env,
    const GURL& url,
    jni_zero::JavaRef<JRunnable> callback) {
  PrefetchContainer::SetPrefetchResponseCompletedCallbackForTesting(
      base::BindRepeating(
          [](const GURL& url,
             const jni_zero::ScopedJavaGlobalRef<JRunnable>& callback,
             base::WeakPtr<PrefetchContainer> container) {
            PrefetchKey key{std::nullopt, url};
            if (key == container->key()) {
              jni_zero::RunRunnable(callback);
            }
          },
          url, jni_zero::ScopedJavaGlobalRef<JRunnable>(callback)));
}

}  // namespace content

DEFINE_JNI(PrefetchTestUtil)
