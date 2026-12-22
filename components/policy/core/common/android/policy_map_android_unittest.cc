// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/android/policy_map_android.h"

#include <jni.h>

#include <vector>

#include "base/android/jni_string.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/policy/android/test_jni_headers/PolicyMapTestSupporter_jni.h"

namespace policy {
namespace android {
namespace {

constexpr char kPolicyName[] = "policy-name";

}  // namespace

class PolicyMapAndroidTest : public ::testing::Test {
 public:
  PolicyMapAndroidTest() = default;
  ~PolicyMapAndroidTest() override = default;

  void SetPolicy(base::Value&& value) {
    policy_map_.Set(kPolicyName, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                    POLICY_SOURCE_PLATFORM, std::move(value), nullptr);
  }

  raw_ptr<JNIEnv> env_ = jni_zero::AttachCurrentThread();
  PolicyMap policy_map_;
  PolicyMapAndroid policy_map_android_{policy_map_};
  jni_zero::ScopedJavaLocalRef<JPolicyMapTestSupporter> j_support_ =
      PolicyMapTestSupporterJni::New(env_, policy_map_android_.GetJavaObject());
  jni_zero::ScopedJavaLocalRef<jstring> policy_name_android_ =
      base::android::ConvertUTF8ToJavaString(env_, kPolicyName);
};

TEST_F(PolicyMapAndroidTest, IntPolicy) {
  j_support_->verifyIntPolicy(env_, policy_name_android_, /*hasValue=*/false,
                              /*expectedValue=*/0);
  int value = 42;
  SetPolicy(base::Value(value));
  j_support_->verifyIntPolicy(env_, policy_name_android_, /*hasValue=*/true,
                              value);

  value = -42;
  SetPolicy(base::Value(value));
  j_support_->verifyIntPolicy(env_, policy_name_android_, /*hasValue=*/true,
                              value);
}

TEST_F(PolicyMapAndroidTest, BooleanPolicy) {
  j_support_->verifyBooleanPolicy(env_, policy_name_android_,
                                  /*hasValue=*/false, /*expectedValue=*/false);
  bool value = true;
  SetPolicy(base::Value(value));
  j_support_->verifyBooleanPolicy(env_, policy_name_android_, /*hasValue=*/true,
                                  value);
}

TEST_F(PolicyMapAndroidTest, StringPolicy) {
  j_support_->verifyStringPolicy(env_, policy_name_android_,
                                 /*expectedValue=*/nullptr);
  std::string value = "policy-value";
  SetPolicy(base::Value(value));
  j_support_->verifyStringPolicy(
      env_, policy_name_android_,
      base::android::ConvertUTF8ToJavaString(env_, value));
}

TEST_F(PolicyMapAndroidTest, DictPolicy) {
  j_support_->verifyDictPolicy(env_, policy_name_android_,
                               /*expectedValue=*/nullptr);
  base::DictValue value;
  value.Set("key", 42);
  SetPolicy(base::Value(std::move(value)));
  j_support_->verifyDictPolicy(
      env_, policy_name_android_,
      base::android::ConvertUTF8ToJavaString(env_, R"({"key":42})"));
}

TEST_F(PolicyMapAndroidTest, ListPolicy) {
  j_support_->verifyListPolicy(env_, policy_name_android_,
                               /*expectedValue=*/nullptr);
  base::ListValue value;
  value.Append("value-1");
  value.Append("value-2");
  SetPolicy(base::Value(std::move(value)));
  j_support_->verifyListPolicy(
      env_, policy_name_android_,
      base::android::ConvertUTF8ToJavaString(env_, R"(["value-1","value-2"])"));
}

}  // namespace android
}  // namespace policy

DEFINE_JNI(PolicyMapTestSupporter)
