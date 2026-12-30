// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/public/android/segmentation_platform_conversion_bridge.h"

#include "base/android/jni_string.h"
#include "base/memory/scoped_refptr.h"
#include "components/segmentation_platform/public/prediction_options.h"
#include "components/segmentation_platform/public/segment_selection_result.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/segmentation_platform/public/jni_headers/SegmentationPlatformConversionBridge_jni.h"

namespace segmentation_platform {

// static
jni_zero::ScopedJavaLocalRef<JSegmentSelectionResult>
SegmentationPlatformConversionBridge::CreateJavaSegmentSelectionResult(
    JNIEnv* env,
    const SegmentSelectionResult& result) {
  int selected_segment = result.segment.has_value()
                             ? result.segment.value()
                             : proto::SegmentId::OPTIMIZATION_TARGET_UNKNOWN;
  return SegmentationPlatformConversionBridgeJni::createSegmentSelectionResult(
      env, result.is_ready, selected_segment, result.rank.has_value(),
      result.rank.has_value() ? *result.rank : 0);
}

// static
jni_zero::ScopedJavaLocalRef<JClassificationResult>
SegmentationPlatformConversionBridge::CreateJavaClassificationResult(
    JNIEnv* env,
    const ClassificationResult& result) {
  return SegmentationPlatformConversionBridgeJni::createClassificationResult(
      env, static_cast<int>(result.status), result.ordered_labels,
      static_cast<int>(result.request_id.value()));
}

}  // namespace segmentation_platform

DEFINE_JNI(SegmentationPlatformConversionBridge)
