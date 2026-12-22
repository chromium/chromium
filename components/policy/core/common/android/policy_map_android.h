// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_CORE_COMMON_ANDROID_POLICY_MAP_ANDROID_H_
#define COMPONENTS_POLICY_CORE_COMMON_ANDROID_POLICY_MAP_ANDROID_H_

#include "base/memory/raw_ref.h"
#include "components/policy/android/jni_headers/PolicyMap_shared_jni.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_export.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
class Value;
}

namespace policy {
namespace android {

// PolicyMap bridge class that is used for Android.
class POLICY_EXPORT PolicyMapAndroid {
 public:
  explicit PolicyMapAndroid(const PolicyMap& policy_map);
  PolicyMapAndroid(const PolicyMapAndroid&) = delete;
  PolicyMapAndroid& operator=(const PolicyMapAndroid&) = delete;

  ~PolicyMapAndroid();

  bool HasValue(JNIEnv* env, jni_zero::JavaRef<jstring> policy) const;

  int32_t GetIntValue(JNIEnv* env, jni_zero::JavaRef<jstring> policy) const;

  bool GetBooleanValue(JNIEnv* env, jni_zero::JavaRef<jstring> policy) const;

  jni_zero::ScopedJavaLocalRef<jstring> GetStringValue(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> policy) const;

  jni_zero::ScopedJavaLocalRef<jstring> GetListValue(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> policy) const;

  jni_zero::ScopedJavaLocalRef<jstring> GetDictValue(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> policy) const;

  bool Equals(int64_t other) const;

  jni_zero::ScopedJavaLocalRef<JPolicyMap> GetJavaObject();

 private:
  jni_zero::ScopedJavaLocalRef<jstring> GetListOrDictValue(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> policy,
      bool is_dict) const;

  const base::Value* GetValue(JNIEnv* env,
                              jni_zero::JavaRef<jstring> policy) const;

  const raw_ref<const PolicyMap> policy_map_;

  jni_zero::ScopedJavaGlobalRef<JPolicyMap> java_ref_;
};

}  // namespace android
}  // namespace policy

#endif  // COMPONENTS_POLICY_CORE_COMMON_ANDROID_POLICY_MAP_ANDROID_H_
