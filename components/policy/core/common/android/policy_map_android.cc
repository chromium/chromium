// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/android/policy_map_android.h"

#include <optional>
#include <string>

#include "base/android/jni_string.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/policy/android/jni_headers/PolicyMap_jni.h"

namespace policy {
namespace android {

PolicyMapAndroid::PolicyMapAndroid(const PolicyMap& policy_map)
    : policy_map_(policy_map) {}

PolicyMapAndroid::~PolicyMapAndroid() = default;

bool PolicyMapAndroid::HasValue(const std::string& policy) const {
  return GetValue(policy) != nullptr;
}

int32_t PolicyMapAndroid::GetIntValue(const std::string& policy) const {
  const base::Value* value = GetValue(policy);
  DCHECK(value && value->is_int())
      << "The policy must exist and be stored as integer.";
  return value->GetInt();
}

bool PolicyMapAndroid::GetBooleanValue(const std::string& policy) const {
  const base::Value* value = GetValue(policy);
  DCHECK(value && value->is_bool())
      << "The policy must exist and be stored as boolean.";
  return value->GetBool();
}

std::optional<std::string> PolicyMapAndroid::GetStringValue(
    const std::string& policy) const {
  const base::Value* value = GetValue(policy);
  if (!value) {
    return std::nullopt;
  }
  DCHECK(value->is_string()) << "The policy must be stored as string.";
  return value->GetString();
}

std::optional<std::string> PolicyMapAndroid::GetListValue(
    const std::string& policy) const {
  return GetListOrDictValue(policy, /*is_dict=*/false);
}

std::optional<std::string> PolicyMapAndroid::GetDictValue(
    const std::string& policy) const {
  return GetListOrDictValue(policy, /*is_dict=*/true);
}

bool PolicyMapAndroid::Equals(int64_t other) const {
  return policy_map_->Equals(
      *reinterpret_cast<PolicyMapAndroid*>(other)->policy_map_);
}

jni_zero::ScopedJavaLocalRef<JPolicyMap> PolicyMapAndroid::GetJavaObject() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (!java_ref_) {
    java_ref_.Reset(PolicyMapJni::New(env, reinterpret_cast<intptr_t>(this)));
  }
  return jni_zero::ScopedJavaLocalRef<JPolicyMap>(java_ref_);
}

std::optional<std::string> PolicyMapAndroid::GetListOrDictValue(
    const std::string& policy,
    bool is_dict) const {
  const base::Value* value = GetValue(policy);
  if (!value) {
    return std::nullopt;
  }
#if DCHECK_IS_ON()
  if (is_dict)
    DCHECK(value->is_dict()) << "The policy must be stored as dictionary.";
  else
    DCHECK(value->is_list()) << "The policy must be stored as list.";
#endif  // DCHECK_IS_ON()
  // Reserve `std::nullopt` for missing policies, and return "" if
  // serialization fails for a present policy to preserve prior behavior.
  return base::WriteJson(*value).value_or("");
}

const base::Value* PolicyMapAndroid::GetValue(const std::string& policy) const {
  // It is safe to use `GetValueUnsafe()` as multiple policy types are handled.
  return policy_map_->GetValueUnsafe(policy);
}

}  // namespace android
}  // namespace policy

DEFINE_JNI(PolicyMap)
