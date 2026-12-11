// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/threading/scoped_blocking_call.h"

#include "base/location.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/tasks_jni/ScopedBlockingCall_jni.h"

namespace base::android {

static jni_zero::JniUniquePtr<ScopedBlockingCall> JNI_ScopedBlockingCall_Create(
    JNIEnv* env,
    bool will_block) {
  return jni_zero::MakeUnique<ScopedBlockingCall>(
      FROM_HERE,
      will_block ? BlockingType::WILL_BLOCK : BlockingType::MAY_BLOCK);
}

}  // namespace base::android

DEFINE_JNI(ScopedBlockingCall)
