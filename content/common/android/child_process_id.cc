// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/android/child_process_id.h"

#include "content/public/android/content_main_dex_jni/ChildProcessId_jni.h"
#include "content/public/common/content_constants.h"

namespace jni_zero {

// static
content::ChildProcessId
FromJniTrait<content::ChildProcessId, JChildProcessId>::Convert(
    JNIEnv* env,
    JavaRef<JChildProcessId> j_object) {
  if (!j_object) {
    return content::ChildProcessId();
  }
  return content::ChildProcessId(
      content::Java_ChildProcessId_getProcessIdForSerialization(env, j_object));
}

// static
ScopedJavaLocalRef<JChildProcessId>
ToJniTrait<JChildProcessId, content::ChildProcessId>::Convert(
    JNIEnv* env,
    const content::ChildProcessId& process_id) {
  // Normalise invalid IDs to kInvalidChildProcessUniqueId (-1).
  int32_t value = content::kInvalidChildProcessUniqueId;
  if (process_id) {
    value = process_id.value();
  }
  return content::Java_ChildProcessId_Constructor(env, value);
}

}  // namespace jni_zero

DEFINE_JNI(ChildProcessId)
