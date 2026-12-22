// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/android/android_combined_policy_provider.h"

#include <memory>

#include "base/android/jni_string.h"
#include "components/policy/core/common/android/policy_converter.h"
#include "components/policy/core/common/policy_logger.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/policy/android/jni_headers/CombinedPolicyProvider_jni.h"

using jni_zero::AttachCurrentThread;

namespace {

bool g_wait_for_policies = false;

}  // namespace

namespace policy {
namespace android {

AndroidCombinedPolicyProvider::AndroidCombinedPolicyProvider(
    SchemaRegistry* registry)
    : initialized_(!g_wait_for_policies) {
  policy_converter_ =
      std::make_unique<policy::android::PolicyConverter>(registry);
  java_combined_policy_provider_.Reset(CombinedPolicyProviderJni::linkNative(
      AttachCurrentThread(), reinterpret_cast<intptr_t>(this),
      policy_converter_->GetJavaObject()));
}

AndroidCombinedPolicyProvider::~AndroidCombinedPolicyProvider() {
  CombinedPolicyProviderJni::linkNative(AttachCurrentThread(),
                                        /*nativeCombinedPolicyProvider=*/0,
                                        /*policyConverter=*/nullptr);
  java_combined_policy_provider_.Reset();
}

void AndroidCombinedPolicyProvider::RefreshPolicies(PolicyFetchReason reason) {
  java_combined_policy_provider_->refreshPolicies(AttachCurrentThread());
}

void AndroidCombinedPolicyProvider::FlushPolicies() {
  initialized_ = true;
  UpdatePolicy(policy_converter_->GetPolicyBundle());
}

// static
void AndroidCombinedPolicyProvider::SetShouldWaitForPolicy(
    bool should_wait_for_policy) {
  VLOG_POLICY(2, POLICY_PROCESSING)
      << "SetShouldWaitForPolicy: " << should_wait_for_policy;
  g_wait_for_policies = should_wait_for_policy;
}

bool AndroidCombinedPolicyProvider::IsInitializationComplete(
    PolicyDomain domain) const {
  return initialized_;
}

bool AndroidCombinedPolicyProvider::IsFirstPolicyLoadComplete(
    PolicyDomain domain) const {
  return IsInitializationComplete(domain);
}

}  // namespace android
}  // namespace policy

DEFINE_JNI(CombinedPolicyProvider)
