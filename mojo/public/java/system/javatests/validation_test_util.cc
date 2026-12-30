// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/android/jni_string.h"
#include "base/test/test_support_android.h"
#include "mojo/public/cpp/bindings/tests/validation_test_input_parser.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "mojo/public/java/system/mojo_javatests_jni/ValidationTestUtil_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace mojo {
namespace android {

static ScopedJavaLocalRef<JValidationTestUtil_Data>
JNI_ValidationTestUtil_ParseData(JNIEnv* env,
                                 const std::string& data_as_string) {
  std::vector<uint8_t> data;
  size_t num_handles;
  std::string error_message;
  if (!test::ParseValidationTestInput(data_as_string, &data, &num_handles,
                                      &error_message)) {
    return ValidationTestUtilJni::buildData(env, /*data=*/nullptr,
                                            /*handlesCount=*/0, error_message);
  }
  ScopedJavaLocalRef<JByteBuffer> byte_buffer =
      jni_zero::NewDirectByteBufferCopying(env, data);
  return ValidationTestUtilJni::buildData(env, byte_buffer, num_handles,
                                          /*errorMessage=*/std::nullopt);
}

}  // namespace android
}  // namespace mojo

DEFINE_JNI(ValidationTestUtil)
