// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEGMENTATION_PLATFORM_PUBLIC_ANDROID_PREDICTION_OPTIONS_ANDROID_H_
#define COMPONENTS_SEGMENTATION_PLATFORM_PUBLIC_ANDROID_PREDICTION_OPTIONS_ANDROID_H_

#include "components/segmentation_platform/public/jni_headers/PredictionOptions_shared_jni.h"
#include "components/segmentation_platform/public/prediction_options.h"
#include "third_party/jni_zero/jni_zero.h"

namespace segmentation_platform {

class PredictionOptionsAndroid {
 public:
  static PredictionOptions ToNativePredictionOptions(
      JNIEnv* env,
      jni_zero::JavaRef<JPredictionOptions> j_prediction_options);

  static void FromJavaParams(const int64_t target,
                             const bool on_demand_execution,
                             const bool can_update_cache_for_future_requests,
                             const bool fallback_allowed);
};

}  // namespace segmentation_platform

#endif  // COMPONENTS_SEGMENTATION_PLATFORM_PUBLIC_ANDROID_PREDICTION_OPTIONS_ANDROID_H_
