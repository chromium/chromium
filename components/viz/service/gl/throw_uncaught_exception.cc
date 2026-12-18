// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/gl/throw_uncaught_exception.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/viz/service/service_jni_headers/ThrowUncaughtException_jni.h"

namespace viz {

void ThrowUncaughtException() {
  Java_ThrowUncaughtException_post(jni_zero::AttachCurrentThread());
}

}  // namespace viz

DEFINE_JNI(ThrowUncaughtException)
