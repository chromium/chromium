// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/embedder_support/android/simple_factory_key/simple_factory_key_handle.h"

#include "components/keyed_service/core/simple_factory_key.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/embedder_support/android/simple_factory_key_jni/SimpleFactoryKeyHandle_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;

namespace simple_factory_key {

// static
SimpleFactoryKey* SimpleFactoryKeyFromJavaHandle(JavaRef<jobject> jhandle) {
  if (!jhandle)
    return nullptr;

  return reinterpret_cast<SimpleFactoryKey*>(
      Java_SimpleFactoryKeyHandle_getNativeSimpleFactoryKeyPointer(
          AttachCurrentThread(), jhandle));
}

}  // namespace simple_factory_key

DEFINE_JNI(SimpleFactoryKeyHandle)
