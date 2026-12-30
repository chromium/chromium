// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEGMENTATION_PLATFORM_INTERNAL_ANDROID_SEGMENTATION_PLATFORM_SERVICE_ANDROID_H_
#define COMPONENTS_SEGMENTATION_PLATFORM_INTERNAL_ANDROID_SEGMENTATION_PLATFORM_SERVICE_ANDROID_H_

#include <jni.h>

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "components/segmentation_platform/internal/jni_headers/SegmentationPlatformServiceImpl_shared_jni.h"
#include "components/segmentation_platform/public/input_context.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace segmentation_platform {

// Helper class responsible for bridging the SegmentationPlatformService between
// C++ and Java.
class SegmentationPlatformServiceAndroid : public base::SupportsUserData::Data {
 public:
  explicit SegmentationPlatformServiceAndroid(
      SegmentationPlatformService* service);
  ~SegmentationPlatformServiceAndroid() override;

  void GetSelectedSegment(
      const std::string& segmentation_key,
      jni_zero::JavaRef<JCallback<JSegmentSelectionResult>> j_callback);

  void GetClassificationResult(
      JNIEnv* env,
      const std::string& segmentation_key,
      jni_zero::JavaRef<JPredictionOptions> j_prediction_options,
      jni_zero::JavaRef<JInputContext> j_input_context,
      jni_zero::JavaRef<JCallback<JClassificationResult>> j_callback);

  jni_zero::ScopedJavaLocalRef<JSegmentSelectionResult> GetCachedSegmentResult(
      JNIEnv* env,
      const std::string& segmentation_key);

  void GetInputKeysForModel(const std::string& segmentation_key,
                            InputContextKeysCallback callback);

  void CollectTrainingData(JNIEnv* env,
                           int32_t j_segment_id,
                           int64_t j_request_id,
                           int64_t j_ukm_source_id,
                           jni_zero::JavaRef<JTrainingLabels> j_param,
                           jni_zero::JavaRef<JCallback<JBoolean>> j_callback);

  jni_zero::ScopedJavaLocalRef<JSegmentationPlatformServiceImpl>
  GetJavaObject();

 private:
  // A reference to the Java counterpart of this class.  See
  // SegmentationPlatformServiceImpl.java.
  jni_zero::ScopedJavaGlobalRef<JSegmentationPlatformServiceImpl> java_obj_;

  // Not owned.
  raw_ptr<SegmentationPlatformService> segmentation_platform_service_;
};

}  // namespace segmentation_platform

#endif  // COMPONENTS_SEGMENTATION_PLATFORM_INTERNAL_ANDROID_SEGMENTATION_PLATFORM_SERVICE_ANDROID_H_
