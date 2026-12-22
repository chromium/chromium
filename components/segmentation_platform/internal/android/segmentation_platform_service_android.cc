// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/internal/android/segmentation_platform_service_android.h"

#include <memory>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_base.h"
#include "components/segmentation_platform/public/android/input_context_android.h"
#include "components/segmentation_platform/public/android/prediction_options_android.h"
#include "components/segmentation_platform/public/android/segmentation_platform_conversion_bridge.h"
#include "components/segmentation_platform/public/android/training_labels_android.h"
#include "components/segmentation_platform/public/input_context.h"
#include "components/segmentation_platform/public/prediction_options.h"
#include "components/segmentation_platform/public/proto/segmentation_platform.pb.h"
#include "components/segmentation_platform/public/result.h"
#include "components/segmentation_platform/public/segment_selection_result.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "components/segmentation_platform/public/trigger.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/segmentation_platform/internal/jni_headers/SegmentationPlatformServiceImpl_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace segmentation_platform {
namespace {

const char kSegmentationPlatformServiceBridgeKey[] =
    "segmentation_platform_service_bridge";

void RunGetSelectedSegmentCallback(
    JavaRef<JCallback<JSegmentSelectionResult>> j_callback,
    const SegmentSelectionResult& result) {
  JNIEnv* env = AttachCurrentThread();
  base::android::RunObjectCallbackAndroid(
      j_callback,
      SegmentationPlatformConversionBridge::CreateJavaSegmentSelectionResult(
          env, result));
}

void RunGetClassificationResultCallback(
    JavaRef<JCallback<JClassificationResult>> j_callback,
    const ClassificationResult& result) {
  JNIEnv* env = AttachCurrentThread();
  base::android::RunObjectCallbackAndroid(
      j_callback,
      SegmentationPlatformConversionBridge::CreateJavaClassificationResult(
          env, result));
}

void RunInputKeysForModelCallback(
    JavaRef<JCallback<JArray<jstring>>> j_callback,
    std::set<std::string> input_keys) {
  JNIEnv* env = AttachCurrentThread();
  std::vector<std::string> inputs_vector(input_keys.begin(), input_keys.end());
  base::android::RunObjectCallbackAndroid(
      j_callback, base::android::ToJavaArrayOfStrings(env, inputs_vector));
}

}  // namespace

// This function is declared in segmentation_platform_service.h and
// should be linked in to any binary using
// SegmentationPlatformService::GetJavaObject. static
ScopedJavaLocalRef<JSegmentationPlatformService>
SegmentationPlatformService::GetJavaObject(
    SegmentationPlatformService* service) {
  if (!service->GetUserData(kSegmentationPlatformServiceBridgeKey)) {
    service->SetUserData(
        kSegmentationPlatformServiceBridgeKey,
        std::make_unique<SegmentationPlatformServiceAndroid>(service));
  }

  SegmentationPlatformServiceAndroid* bridge =
      static_cast<SegmentationPlatformServiceAndroid*>(
          service->GetUserData(kSegmentationPlatformServiceBridgeKey));

  // `SegmentationPlatformServiceImpl` implements
  // `SegmentationPlatformService`, but JNI mirror types have a flat hierarchy.
  return bridge->GetJavaObject().As<JSegmentationPlatformService>();
}

SegmentationPlatformServiceAndroid::SegmentationPlatformServiceAndroid(
    SegmentationPlatformService* segmentation_platform_service)
    : segmentation_platform_service_(segmentation_platform_service) {
  DCHECK(segmentation_platform_service_);
  JNIEnv* env = AttachCurrentThread();
  java_obj_.Reset(env, SegmentationPlatformServiceImplJni::create(
                           env, reinterpret_cast<int64_t>(this)));
}

SegmentationPlatformServiceAndroid::~SegmentationPlatformServiceAndroid() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->clearNativePtr(env);
}

void SegmentationPlatformServiceAndroid::GetSelectedSegment(
    const std::string& segmentation_key,
    JavaRef<JCallback<JSegmentSelectionResult>> jcallback) {
  segmentation_platform_service_->GetSelectedSegment(
      segmentation_key,
      base::BindOnce(
          &RunGetSelectedSegmentCallback,
          ScopedJavaGlobalRef<JCallback<JSegmentSelectionResult>>(jcallback)));
}

void SegmentationPlatformServiceAndroid::GetClassificationResult(
    JNIEnv* env,
    const std::string& segmentation_key,
    JavaRef<JPredictionOptions> j_prediction_options,
    JavaRef<JInputContext> j_input_context,
    JavaRef<JCallback<JClassificationResult>> j_callback) {
  scoped_refptr<InputContext> native_input_context =
      InputContextAndroid::ToNativeInputContext(env, j_input_context);
  PredictionOptions native_prediction_options =
      PredictionOptionsAndroid::ToNativePredictionOptions(env,
                                                          j_prediction_options);

  segmentation_platform_service_->GetClassificationResult(
      segmentation_key, native_prediction_options, native_input_context,
      base::BindOnce(
          &RunGetClassificationResultCallback,
          ScopedJavaGlobalRef<JCallback<JClassificationResult>>(j_callback)));
}

ScopedJavaLocalRef<JSegmentSelectionResult>
SegmentationPlatformServiceAndroid::GetCachedSegmentResult(
    JNIEnv* env,
    const std::string& segmentation_key) {
  return SegmentationPlatformConversionBridge::CreateJavaSegmentSelectionResult(
      env,
      segmentation_platform_service_->GetCachedSegmentResult(segmentation_key));
}

void SegmentationPlatformServiceAndroid::GetInputKeysForModel(
    const std::string& segmentation_key,
    JavaRef<JCallback<JArray<jstring>>> j_callback) {
  segmentation_platform_service_->GetInputKeysForModel(
      segmentation_key,
      base::BindOnce(
          &RunInputKeysForModelCallback,
          ScopedJavaGlobalRef<JCallback<JArray<jstring>>>(j_callback)));
}

void SegmentationPlatformServiceAndroid::CollectTrainingData(
    JNIEnv* env,
    int32_t j_segment_id,
    int64_t j_request_id,
    int64_t j_ukm_source_id,
    JavaRef<JTrainingLabels> j_param,
    JavaRef<JCallback<JBoolean>> j_callback) {
  segmentation_platform::TrainingLabels training_labels =
      TrainingLabelsAndroid::ToNativeTrainingLabels(env, j_param);

  segmentation_platform_service_->CollectTrainingData(
      static_cast<proto::SegmentId>(j_segment_id),
      segmentation_platform::TrainingRequestId::FromUnsafeValue(j_request_id),
      j_ukm_source_id, std::move(training_labels),
      base::BindOnce(&base::android::RunBooleanCallbackAndroid,
                     ScopedJavaGlobalRef<JCallback<JBoolean>>(j_callback)));
}

ScopedJavaLocalRef<JSegmentationPlatformServiceImpl>
SegmentationPlatformServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<JSegmentationPlatformServiceImpl>(java_obj_);
}

}  // namespace segmentation_platform

DEFINE_JNI(SegmentationPlatformServiceImpl)
