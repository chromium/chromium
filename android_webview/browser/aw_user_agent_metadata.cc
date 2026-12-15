// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_user_agent_metadata.h"

#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/strings/string_number_conversions.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwUserAgentMetadata_jni.h"

using base::android::Java2dStringArrayTo2dStringVector;
using base::android::ToJavaArrayOfStringArray;
using jni_zero::ScopedJavaLocalRef;

namespace android_webview {

blink::UserAgentMetadata FromJavaAwUserAgentMetadata(
    JNIEnv* env,
    jni_zero::JavaRef<JAwUserAgentMetadata> java_ua_metadata) {
  blink::UserAgentMetadata ua_metadata;

  std::vector<std::vector<std::string>> brand_version_list;
  ScopedJavaLocalRef<JArray<JArray<jstring>>> java_brand_version_list =
      java_ua_metadata->Get_mBrandVersionList(env);
  if (java_brand_version_list) {
    Java2dStringArrayTo2dStringVector(env, java_brand_version_list,
                                      &brand_version_list);
  }

  std::vector<blink::UserAgentBrandVersion> brand_major_version_list;
  std::vector<blink::UserAgentBrandVersion> brand_full_version_list;
  for (const auto& bv : brand_version_list) {
    // java brand version object will include: brand, major_version, and
    // full_version in each brand version item.
    CHECK(bv.size() == 3);

    // brand major version
    brand_major_version_list.emplace_back(bv[0], bv[1]);

    // brand full version
    if (!bv[2].empty()) {
      brand_full_version_list.emplace_back(bv[0], bv[2]);
    }
  }

  // Apply user-agent metadata overrides.
  if (!brand_major_version_list.empty()) {
    ua_metadata.brand_version_list = std::move(brand_major_version_list);
  }

  if (!brand_full_version_list.empty()) {
    ua_metadata.brand_full_version_list = std::move(brand_full_version_list);
  }

  ua_metadata.full_version = java_ua_metadata->Get_mFullVersion(env);
  ua_metadata.platform = java_ua_metadata->Get_mPlatform(env);
  ua_metadata.platform_version = java_ua_metadata->Get_mPlatformVersion(env);
  ua_metadata.architecture = java_ua_metadata->Get_mArchitecture(env);
  ua_metadata.model = java_ua_metadata->Get_mModel(env);
  ua_metadata.mobile = java_ua_metadata->Get_mMobile(env);

  std::string bitness =
      base::NumberToString(java_ua_metadata->Get_mBitness(env));
  // Java using int 0 to represent as default empty bitness.
  ua_metadata.bitness = bitness == "0" ? "" : bitness;

  ua_metadata.wow64 = java_ua_metadata->Get_mWow64(env);
  ua_metadata.form_factors = java_ua_metadata->Get_mFormFactors(env);

  return ua_metadata;
}

ScopedJavaLocalRef<JAwUserAgentMetadata> ToJavaAwUserAgentMetadata(
    JNIEnv* env,
    const blink::UserAgentMetadata& ua_metadata) {
  std::vector<std::vector<std::string>> brand_version_list;
  std::vector<std::vector<std::string>> brand_full_version_list;
  for (const auto& bv : ua_metadata.brand_version_list) {
    brand_version_list.emplace_back(
        std::vector<std::string>{bv.brand, bv.version});
  }
  for (const auto& bv : ua_metadata.brand_full_version_list) {
    brand_full_version_list.emplace_back(
        std::vector<std::string>{bv.brand, bv.version});
  }

  auto java_brand_version_list =
      ToJavaArrayOfStringArray(env, brand_version_list)
          .As<JArray<JArray<jstring>>>();
  auto java_brand_full_version_list =
      ToJavaArrayOfStringArray(env, brand_full_version_list)
          .As<JArray<JArray<jstring>>>();

  return AwUserAgentMetadataJni::create(
      env, java_brand_version_list, java_brand_full_version_list,
      ua_metadata.full_version, ua_metadata.platform,
      ua_metadata.platform_version, ua_metadata.architecture, ua_metadata.model,
      ua_metadata.mobile, ua_metadata.bitness, ua_metadata.wow64,
      ua_metadata.form_factors);
}

}  // namespace android_webview

DEFINE_JNI(AwUserAgentMetadata)
