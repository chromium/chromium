// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_ANDROID_JNI_STRING_H_
#define BASE_ANDROID_JNI_STRING_H_

#include <jni.h>

#include <string>
#include <string_view>

#include "base/base_export.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
namespace android {

// Convert a Java string to UTF8. Returns a std string.
BASE_EXPORT void ConvertJavaStringToUTF8(JNIEnv* env,
                                         jstring str,
                                         std::string* result);
BASE_EXPORT std::string ConvertJavaStringToUTF8(JNIEnv* env, jstring str);
BASE_EXPORT std::string ConvertJavaStringToUTF8(jni_zero::JavaRef<jstring> str);
BASE_EXPORT std::string ConvertJavaStringToUTF8(JNIEnv* env,
                                                jni_zero::JavaRef<jstring> str);

// Convert a std string to Java string.
BASE_EXPORT jni_zero::ScopedJavaLocalRef<jstring> ConvertUTF8ToJavaString(
    JNIEnv* env,
    std::string_view str);

// Convert a Java string to UTF16. Returns a std::u16string.
BASE_EXPORT void ConvertJavaStringToUTF16(JNIEnv* env,
                                          jstring str,
                                          std::u16string* result);
BASE_EXPORT std::u16string ConvertJavaStringToUTF16(JNIEnv* env, jstring str);
BASE_EXPORT std::u16string ConvertJavaStringToUTF16(
    jni_zero::JavaRef<jstring> str);
BASE_EXPORT std::u16string ConvertJavaStringToUTF16(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> str);

// Convert a std::u16string to a Java string.
BASE_EXPORT jni_zero::ScopedJavaLocalRef<jstring> ConvertUTF16ToJavaString(
    JNIEnv* env,
    std::u16string_view str);

}  // namespace android
}  // namespace base

namespace jni_zero {

template <>
struct FromJniTrait<std::string, jstring> {
  static std::string Convert(JNIEnv* env, JavaRef<jstring> input) {
    return base::android::ConvertJavaStringToUTF8(env, input.obj());
  }
};

template <>
struct ToJniTrait<jstring, std::string_view> {
  static ScopedJavaLocalRef<jstring> Convert(JNIEnv* env,
                                             std::string_view input) {
    return base::android::ConvertUTF8ToJavaString(env, input);
  }
};

template <>
struct ToJniTrait<jstring, std::string> {
  static ScopedJavaLocalRef<jstring> Convert(JNIEnv* env,
                                             const std::string& input) {
    return ToJniTrait<jstring, std::string_view>::Convert(env, input);
  }
};

template <>
struct ToJniTrait<jstring, const char*> {
  static ScopedJavaLocalRef<jstring> Convert(JNIEnv* env, const char* input) {
    if (!input) {
      return nullptr;
    }
    return ToJniTrait<jstring, std::string_view>::Convert(env, input);
  }
};

template <>
struct FromJniTrait<std::u16string, jstring> {
  static std::u16string Convert(JNIEnv* env, JavaRef<jstring> input) {
    return base::android::ConvertJavaStringToUTF16(env, input.obj());
  }
};

template <>
struct ToJniTrait<jstring, std::u16string_view> {
  static ScopedJavaLocalRef<jstring> Convert(JNIEnv* env,
                                             std::u16string_view input) {
    return base::android::ConvertUTF16ToJavaString(env, input);
  }
};

template <>
struct ToJniTrait<jstring, std::u16string> {
  static ScopedJavaLocalRef<jstring> Convert(JNIEnv* env,
                                             const std::u16string& input) {
    return ToJniTrait<jstring, std::u16string_view>::Convert(env, input);
  }
};

template <>
struct ToJniTrait<jstring, const char16_t*> {
  static ScopedJavaLocalRef<jstring> Convert(JNIEnv* env,
                                             const char16_t* input) {
    if (!input) {
      return nullptr;
    }
    return ToJniTrait<jstring, std::u16string_view>::Convert(env, input);
  }
};

}  // namespace jni_zero

#endif  // BASE_ANDROID_JNI_STRING_H_
