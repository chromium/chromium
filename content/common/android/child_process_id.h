// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_COMMON_ANDROID_CHILD_PROCESS_ID_H_
#define CONTENT_COMMON_ANDROID_CHILD_PROCESS_ID_H_

#include "base/android/scoped_java_ref.h"
#include "content/public/android/content_main_dex_jni/ChildProcessId_shared_jni.h"
#include "content/public/common/child_process_id.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

template <>
struct FromJniTrait<content::ChildProcessId, JChildProcessId> {
  static content::ChildProcessId Convert(JNIEnv* env,
                                         JavaRef<JChildProcessId> j_object);
};

template <>
struct ToJniTrait<JChildProcessId, content::ChildProcessId> {
  static ScopedJavaLocalRef<JChildProcessId> Convert(
      JNIEnv* env,
      const content::ChildProcessId& process_id);
};

}  // namespace jni_zero

#endif  // CONTENT_COMMON_ANDROID_CHILD_PROCESS_ID_H_
