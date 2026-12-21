// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/jni_string.h"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "base/android/callback_android.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
namespace android {
namespace {

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

TEST(JniString, FastConversionsUTF8) {
  const std::string kSimpleString = "SimpleTest8";
  JNIEnv* env = AttachCurrentThread();
  std::string result =
      ConvertJavaStringToUTF8(ConvertUTF8ToJavaString(env, kSimpleString));
  EXPECT_EQ(kSimpleString, result);
}

TEST(JniString, FastConversionsUTF16) {
  const std::u16string kSimpleString = u"SimpleTest16";
  JNIEnv* env = AttachCurrentThread();
  std::u16string result =
      ConvertJavaStringToUTF16(ConvertUTF16ToJavaString(env, kSimpleString));
  EXPECT_EQ(kSimpleString, result);
}

TEST(JniString, SlowConversionsUTF8) {
  constexpr auto length = 2048;
  std::array<char, length> kLongArray;
  for (int i = 0; i < length; i++) {
    kLongArray[i] = 'a';
  }
  std::string kLongString;
  kLongString.assign(reinterpret_cast<const char*>(kLongArray.data()),
                     static_cast<size_t>(length));
  JNIEnv* env = AttachCurrentThread();
  std::string result =
      ConvertJavaStringToUTF8(ConvertUTF8ToJavaString(env, kLongString));
  EXPECT_EQ(kLongString, result);
}

TEST(JniString, SlowConversionsUTF16) {
  constexpr auto length = 2048;
  std::array<char16_t, length> kLongArray;
  for (int i = 0; i < length; i++) {
    kLongArray[i] = u'a';
  }
  std::u16string kLongString;
  kLongString.assign(reinterpret_cast<const char16_t*>(kLongArray.data()),
                     static_cast<size_t>(length));
  JNIEnv* env = AttachCurrentThread();
  std::u16string result =
      ConvertJavaStringToUTF16(ConvertUTF16ToJavaString(env, kLongString));
  EXPECT_EQ(kLongString, result);
}

TEST(JniString, EmptyConversionUTF8) {
  const std::string kEmptyString;
  JNIEnv* env = AttachCurrentThread();
  std::string result =
      ConvertJavaStringToUTF8(ConvertUTF8ToJavaString(env, kEmptyString));
  EXPECT_EQ(kEmptyString, result);
}

TEST(JniString, EmptyConversionUTF16) {
  const std::u16string kEmptyString;
  JNIEnv* env = AttachCurrentThread();
  std::u16string result =
      ConvertJavaStringToUTF16(ConvertUTF16ToJavaString(env, kEmptyString));
  EXPECT_EQ(kEmptyString, result);
}

TEST(JniString, TypeConversions) {
  // V2 typed conversions.
  ScopedJavaLocalRef<jstring> j_v2 =
      jni_zero::ToJniType<jstring>(std::string("hello"));
  EXPECT_EQ("hello", jni_zero::FromJniType<std::string>(j_v2));
  const char* null_cstr = nullptr;
  EXPECT_FALSE(jni_zero::ToJniType<jstring>(null_cstr));
  const char16_t* null_u16cstr = nullptr;
  EXPECT_FALSE(jni_zero::ToJniType<jstring>(null_u16cstr));
  EXPECT_EQ(u"hi16", jni_zero::FromJniType<std::u16string>(
                         jni_zero::ToJniType<jstring>(u"hi16")));

  static_assert(jni_zero::internal::HasToJniTrait<jstring, const std::string&>);
  static_assert(jni_zero::internal::HasToJniTrait<jstring, const char*>);
  static_assert(jni_zero::internal::HasToJniTrait<jstring, const char16_t*>);
  static_assert(
      !jni_zero::internal::HasToJniTrait<JInteger, const std::string&>);

  std::vector<std::string> vec = {"a", "b", "c"};
  ScopedJavaLocalRef<JList<jstring>> j_list =
      jni_zero::ToJniType<JList<jstring>>(vec);
  EXPECT_EQ(vec, jni_zero::FromJniType<std::vector<std::string>>(j_list));

  ScopedJavaLocalRef<JArray<jstring>> j_arr =
      jni_zero::ToJniType<JArray<jstring>>(vec, jni_zero::g_string_class);
  EXPECT_EQ(vec, jni_zero::FromJniType<std::vector<std::string>>(j_arr));

  std::map<std::string, std::string> str_map = {{"k1", "v1"}, {"k2", "v2"}};
  ScopedJavaLocalRef<JMap<jstring, jstring>> j_map =
      jni_zero::ToJniType<JMap<jstring, jstring>>(str_map);
  EXPECT_EQ(str_map,
            (jni_zero::FromJniType<std::map<std::string, std::string>>(j_map)));

  // Nested V2 maps and containers of maps.
  using JStrMap = JMap<jstring, jstring>;
  std::map<std::string, std::map<std::string, std::string>> nested_map = {
      {"outer", str_map}};
  ScopedJavaLocalRef<JMap<jstring, JStrMap>> j_nested_map =
      jni_zero::ToJniType<JMap<jstring, JStrMap>>(nested_map);
  EXPECT_EQ(nested_map,
            (jni_zero::FromJniType<
                std::map<std::string, std::map<std::string, std::string>>>(
                j_nested_map)));
  std::vector<std::map<std::string, std::string>> map_vec = {str_map};
  ScopedJavaLocalRef<JList<JStrMap>> j_map_list =
      jni_zero::ToJniType<JList<JStrMap>>(map_vec);
  EXPECT_EQ(
      map_vec,
      (jni_zero::FromJniType<std::vector<std::map<std::string, std::string>>>(
          j_map_list)));

  int cb_arg = 0;
  base::OnceCallback<void(int)> once_cb =
      base::BindOnce([](int* out, int v) { *out = v; }, &cb_arg);
  ScopedJavaLocalRef<JJniOnceCallback<JInteger>> j_once_cb =
      ToJniCallback<JInteger>(std::move(once_cb));
  RunObjectCallbackAndroid(j_once_cb, jni_zero::ToJniType<JInteger>(17));
  EXPECT_EQ(17, cb_arg);
}

template <typename Cb, typename Arg>
concept CanRunObjectCallback =
    requires(Cb cb, Arg arg) { RunObjectCallbackAndroid(cb, arg); };

static_assert(CanRunObjectCallback<jni_zero::JavaRef<JCallback<JInteger>>,
                                   jni_zero::JavaRef<JInteger>>);
static_assert(CanRunObjectCallback<jni_zero::JavaRef<JCallback<JInteger>>,
                                   std::nullptr_t>);
static_assert(!CanRunObjectCallback<jni_zero::JavaRef<jobject>,
                                    jni_zero::JavaRef<jobject>>);
static_assert(!CanRunObjectCallback<jni_zero::JavaRef<JCallback<JInteger>>,
                                    jni_zero::JavaRef<jstring>>);
static_assert(
    !CanRunObjectCallback<jni_zero::JavaRef<JCallback2<JInteger, jstring>>,
                          jni_zero::JavaRef<JInteger>>);

}  // namespace
}  // namespace android
}  // namespace base
