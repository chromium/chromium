// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <jni.h>

#include <string>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/segmentation_platform/segmentation_platform_service_factory.h"
#include "components/segmentation_platform/embedder/home_modules/constants.h"
#include "components/segmentation_platform/embedder/home_modules/home_modules_card_registry.h"
#include "components/segmentation_platform/public/android/input_context_android.h"
#include "components/segmentation_platform/public/android/prediction_options_android.h"
#include "components/segmentation_platform/public/android/segmentation_platform_conversion_bridge.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/segmentation_platform/client_util_jni_headers/HomeModulesRankingHelper_jni.h"

using ::jni_zero::AttachCurrentThread;

namespace {

void RunGetClassificationResultCallback(
    jni_zero::JavaRef<JCallback<JClassificationResult>> j_callback,
    const segmentation_platform::ClassificationResult& result) {
  JNIEnv* env = AttachCurrentThread();
  base::android::RunObjectCallbackAndroid(
      j_callback,
      jni_zero::ScopedJavaLocalRef<JClassificationResult>(
          segmentation_platform::SegmentationPlatformConversionBridge::
              CreateJavaClassificationResult(env, result)));
}

}  // namespace

static void JNI_HomeModulesRankingHelper_GetClassificationResult(
    JNIEnv* env,
    Profile* profile,
    jni_zero::JavaRef<jobject> prediction_options,
    jni_zero::JavaRef<jobject> input_context,
    jni_zero::JavaRef<JCallback<JClassificationResult>> callback) {
  segmentation_platform::SegmentationPlatformService* service =
      segmentation_platform::SegmentationPlatformServiceFactory::GetForProfile(
          profile);
  segmentation_platform::home_modules::HomeModulesCardRegistry* registry =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetHomeModulesCardRegistry(profile);
  scoped_refptr<segmentation_platform::InputContext> native_input_context =
      segmentation_platform::InputContextAndroid::ToNativeInputContext(
          env, input_context);

  segmentation_platform::PredictionOptions native_prediction_options =
      segmentation_platform::PredictionOptionsAndroid::
          ToNativePredictionOptions(env, prediction_options);
  registry->get_rank_fetcher_helper()->GetHomeModulesRank(
      service, native_prediction_options, native_input_context,
      base::BindOnce(
          &RunGetClassificationResultCallback,
          jni_zero::ScopedJavaGlobalRef<JCallback<JClassificationResult>>(
              callback)));
}

static void JNI_HomeModulesRankingHelper_NotifyCardShown(
    Profile* profile,
    const std::string& card_label) {
  CHECK(profile, base::NotFatalUntil::M162);
  segmentation_platform::home_modules::HomeModulesCardRegistry* registry =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetHomeModulesCardRegistry(profile);
  registry->NotifyCardShown(card_label.c_str());
}

static void JNI_HomeModulesRankingHelper_NotifyCardInteracted(
    Profile* profile,
    const std::string& card_label) {
  CHECK(profile, base::NotFatalUntil::M162);
  segmentation_platform::home_modules::HomeModulesCardRegistry* registry =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetHomeModulesCardRegistry(profile);
  registry->NotifyCardInteracted(card_label.c_str());
}

DEFINE_JNI(HomeModulesRankingHelper)
