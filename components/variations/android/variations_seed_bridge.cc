// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/android/variations_seed_bridge.h"

#include <stdint.h>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/time/time.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/variations/android/variations_seed_jni/VariationsSeedBridge_jni.h"

using base::android::ConvertJavaStringToUTF8;
using base::android::ConvertUTF8ToJavaString;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace variations {
namespace android {

std::unique_ptr<variations::SeedResponse> GetVariationsFirstRunSeed() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JArray<int8_t>> j_seed_data =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedData(env);
  ScopedJavaLocalRef<jstring> j_seed_signature =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedSignature(env);
  ScopedJavaLocalRef<jstring> j_seed_country =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedCountry(env);
  ScopedJavaLocalRef<jstring> j_seed_geo_level1 =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedGeoLevel1(env);
  int64_t j_response_date =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedDate(env);
  bool j_is_gzip_compressed =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedIsGzipCompressed(env);

  auto seed = std::make_unique<variations::SeedResponse>();
  if (!j_seed_data.is_null()) {
    base::android::JavaByteArrayToByteVector(env, j_seed_data, &seed->data);
  }
  seed->signature = ConvertJavaStringToUTF8(j_seed_signature);
  seed->country = ConvertJavaStringToUTF8(j_seed_country);
  seed->geo_level1 = ConvertJavaStringToUTF8(j_seed_geo_level1);
  seed->date = base::Time::FromMillisecondsSinceUnixEpoch(
      static_cast<int64_t>(j_response_date));
  seed->is_gzip_compressed = static_cast<bool>(j_is_gzip_compressed);
  return seed;
}

bool HasFirstRunSeed() {
  JNIEnv* env = AttachCurrentThread();
  return VariationsSeedBridgeJni::hasJavaPref(env);
}

void ClearJavaFirstRunPrefs() {
  JNIEnv* env = AttachCurrentThread();
  VariationsSeedBridgeJni::clearFirstRunPrefs(env);
}

void MarkVariationsSeedAsStored() {
  JNIEnv* env = AttachCurrentThread();
  VariationsSeedBridgeJni::markVariationsSeedAsStored(env);
}

void SetJavaFirstRunPrefsForTesting(const std::string& seed_data,
                                    const std::string& seed_signature,
                                    const std::string& seed_country,
                                    const std::string& seed_geo_level1,
                                    int64_t response_date,
                                    bool is_gzip_compressed) {
  JNIEnv* env = AttachCurrentThread();
  VariationsSeedBridgeJni::setVariationsFirstRunSeed(
      env, base::android::ToJavaByteArray(env, seed_data),
      ConvertUTF8ToJavaString(env, seed_signature),
      ConvertUTF8ToJavaString(env, seed_country),
      ConvertUTF8ToJavaString(env, seed_geo_level1),
      static_cast<int64_t>(response_date),
      static_cast<bool>(is_gzip_compressed));
}

bool HasMarkedPrefsForTesting() {
  JNIEnv* env = AttachCurrentThread();
  return VariationsSeedBridgeJni::hasNativePref(env);
}

}  // namespace android
}  // namespace variations

DEFINE_JNI(VariationsSeedBridge)
