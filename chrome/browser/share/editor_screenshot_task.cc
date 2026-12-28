// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/snapshot/snapshot.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/EditorScreenshotTask_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using ui::WindowAndroid;

namespace android {

/**
 * TODO(crbug.com/40107491): Remove this temporary class and instead move
 * chrome/browser/android/feedback/screenshot_task.cc.
 */
static void JNI_EditorScreenshotTask_SnapshotCallback(
    JNIEnv* env,
    JavaRef<JEditorScreenshotTask> callback,
    scoped_refptr<base::RefCountedMemory> png_data) {
  if (png_data.get()) {
    size_t size = png_data->size();
    auto jbytes = jni_zero::AdoptRef(env, env->NewByteArray(size));
    env->SetByteArrayRegion(jbytes.obj(), 0, size, (int8_t*)png_data->front());
    callback->onBytesReceived(env, jbytes);
  } else {
    callback->onBytesReceived(env, /*pngBytes=*/nullptr);
  }
}

static void JNI_EditorScreenshotTask_GrabWindowSnapshotAsync(
    JNIEnv* env,
    JavaRef<JEditorScreenshotTask> jcallback,
    JavaRef<JWindowAndroid> jwindow_android,
    int32_t window_width,
    int32_t window_height) {
  ui::WindowAndroid* window_android =
      ui::WindowAndroid::FromJavaWindowAndroid(jwindow_android);
  gfx::Rect window_bounds(window_width, window_height);
  ui::GrabWindowSnapshotAsPNG(
      window_android, window_bounds,
      base::BindOnce(
          &JNI_EditorScreenshotTask_SnapshotCallback, env,
          ScopedJavaGlobalRef<JEditorScreenshotTask>(env, jcallback)));
}

}  // namespace android

DEFINE_JNI(EditorScreenshotTask)
