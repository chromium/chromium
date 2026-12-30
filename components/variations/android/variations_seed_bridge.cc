// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/android/variations_seed_bridge.h"

#include <stdint.h>

#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/time/time.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/variations/android/variations_seed_jni/VariationsSeedBridge_jni.h"

using jni_zero::AttachCurrentThread;

namespace variations {
namespace android {

std::unique_ptr<variations::SeedResponse> GetVariationsFirstRunSeed() {
  JNIEnv* env = AttachCurrentThread();
  auto seed = std::make_unique<variations::SeedResponse>();
  seed->data = VariationsSeedBridgeJni::getVariationsFirstRunSeedData(env);
  seed->signature =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedSignature(env);
  seed->country =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedCountry(env);
  seed->geo_level1 =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedGeoLevel1(env);
  seed->date = base::Time::FromMillisecondsSinceUnixEpoch(
      VariationsSeedBridgeJni::getVariationsFirstRunSeedDate(env));
  seed->is_gzip_compressed =
      VariationsSeedBridgeJni::getVariationsFirstRunSeedIsGzipCompressed(env);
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
      env, seed_data, seed_signature, seed_country, seed_geo_level1,
      response_date, is_gzip_compressed);
}

bool HasMarkedPrefsForTesting() {
  JNIEnv* env = AttachCurrentThread();
  return VariationsSeedBridgeJni::hasNativePref(env);
}

}  // namespace android
}  // namespace variations

DEFINE_JNI(VariationsSeedBridge)
