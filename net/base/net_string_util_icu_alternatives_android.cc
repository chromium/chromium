// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/android/jni_string.h"
#include "net/base/net_string_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/NetStringUtil_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace net {

namespace {

// Attempts to convert |text| encoded in |charset| to a jstring (Java unicode
// string). Returns the result jstring, or null on failure. Kept as a jstring
// because callers convert it directly to either UTF-8 or UTF-16.
ScopedJavaLocalRef<jstring> ConvertToJstring(std::string_view text,
                                             const char* charset) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_byte_buffer = jni_zero::NewDirectByteBufferNoCopy(
      env, const_cast<char*>(text.data()), text.length());
  return NetStringUtilJni::convertToUnicode(env, java_byte_buffer, charset);
}

}  // namespace

bool ConvertToUtf8(std::string_view text,
                   const char* charset,
                   std::string* output) {
  output->clear();
  ScopedJavaLocalRef<jstring> java_result = ConvertToJstring(text, charset);
  if (java_result.is_null())
    return false;
  *output = base::android::ConvertJavaStringToUTF8(java_result);
  return true;
}

bool ConvertToUtf8AndNormalize(std::string_view text,
                               const char* charset,
                               std::string* output) {
  output->clear();
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_byte_buffer = jni_zero::NewDirectByteBufferNoCopy(
      env, const_cast<char*>(text.data()), text.length());
  std::optional<std::string> result =
      NetStringUtilJni::convertToUnicodeAndNormalize(env, java_byte_buffer,
                                                     charset);
  if (!result) {
    return false;
  }
  *output = std::move(*result);
  return true;
}

bool ConvertToUTF16(std::string_view text,
                    const char* charset,
                    std::u16string* output) {
  output->clear();
  ScopedJavaLocalRef<jstring> java_result = ConvertToJstring(text, charset);
  if (java_result.is_null())
    return false;
  *output = base::android::ConvertJavaStringToUTF16(java_result);
  return true;
}

bool ConvertToUTF16WithSubstitutions(std::string_view text,
                                     const char* charset,
                                     std::u16string* output) {
  output->clear();
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto java_byte_buffer = jni_zero::NewDirectByteBufferNoCopy(
      env, const_cast<char*>(text.data()), text.length());
  std::optional<std::u16string> result =
      NetStringUtilJni::convertToUnicodeWithSubstitutions(env, java_byte_buffer,
                                                          charset);
  if (!result) {
    return false;
  }
  *output = std::move(*result);
  return true;
}

bool ToUpperUsingLocale(std::u16string_view str, std::u16string* output) {
  output->clear();
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::optional<std::u16string> result =
      NetStringUtilJni::toUpperCase(env, str);
  if (!result) {
    return false;
  }
  *output = std::move(*result);
  return true;
}

}  // namespace net

DEFINE_JNI(NetStringUtil)
