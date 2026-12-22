// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>

#include "base/android/feature_map.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "components/background_task_scheduler/features.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/background_task_scheduler/feature_map_jni_headers/BackgroundTaskSchedulerFeatureMap_jni.h"

namespace background_task {

namespace {

base::android::FeatureMap& GetFeatureMap() {
  static constexpr const base::Feature* kFeaturesExposedToJava[] = {
      &kBackgroundTaskSchedulerAsyncIpc,
  };
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava);
  return *kFeatureMap;
}

}  // namespace

static int64_t JNI_BackgroundTaskSchedulerFeatureMap_GetNativeMap(JNIEnv* env) {
  return reinterpret_cast<int64_t>(&GetFeatureMap());
}

}  // namespace background_task

DEFINE_JNI(BackgroundTaskSchedulerFeatureMap)
