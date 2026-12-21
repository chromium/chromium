// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_BYTE_BUFFER_HELPER_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_BYTE_BUFFER_HELPER_H_

#include <jni.h>
#include <stdint.h>

#include <vector>

#include "base/android/jni_bytebuffer.h"
#include "base/check.h"
#include "mojo/public/cpp/bindings/struct_ptr.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments {
namespace android {

// Deserializes a java.nio.ByteBuffer into a native Mojo object. Returns true if
// deserialization is successful.
template <typename T>
bool DeserializeFromJavaByteBuffer(JNIEnv* env,
                                   jni_zero::JavaRef<JByteBuffer> jbuffer,
                                   mojo::StructPtr<T>* out) {
  DCHECK(out);
  base::span<const uint8_t> native_buffer =
      base::android::JavaByteBufferToSpan(env, jbuffer);
  return T::Deserialize(native_buffer.data(), native_buffer.size(), out);
}

// Deserializes a java.nio.ByteBuffer[] into a vector of native Mojo objects.
// The content of |out| is replaced. Returns true if all entries are
// deserialized successfully.
template <typename T>
bool DeserializeFromJavaByteBufferArray(
    JNIEnv* env,
    jni_zero::JavaRef<JArray<JByteBuffer>> jbuffers,
    std::vector<mojo::StructPtr<T>>* out) {
  DCHECK(out);
  out->clear();
  for (const auto& jbuffer : jbuffers.CreateView(env)) {
    mojo::StructPtr<T> data;
    if (!DeserializeFromJavaByteBuffer(env, jbuffer, &data)) {
      out->clear();
      return false;
    }
    out->push_back(std::move(data));
  }
  return true;
}

}  // namespace android
}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_BYTE_BUFFER_HELPER_H_
