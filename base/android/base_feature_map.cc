// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/feature_map.h"
#include "base/base_jni/BaseFeatureMap_jni.h"
#include "base/feature_list.h"
#include "base/features.h"
#include "base/no_destructor.h"

namespace base::android {

namespace {
// Array of features exposed through the Java BaseFeatureMap API. Entries in
// this array may either refer to features defined in //base features.
const base::Feature* const kFeaturesExposedToJava[] = {
    &features::kBackgroundNotPerceptibleBinding,
    &features::kKeepNotPerceptibleBinding,
    &features::kPostPowerMonitorBroadcastReceiverInitToBackground,
    &features::kRebindingChildServiceConnectionController,
    &features::kRebindServiceBatchApi,
    &features::kSplitScreenImeInsetVisibility,
    &features::kUseSharedRebindServiceConnection,
    &features::kShutdownPreNativeThreadPoolAfterStartup,
    &features::kVirtualKeyboardGeometryAndInsetFixes,
};

// static
base::android::FeatureMap* GetFeatureMap() {
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava);
  return kFeatureMap.get();
}

}  // namespace

static int64_t JNI_BaseFeatureMap_GetNativeMap(JNIEnv* env) {
  return reinterpret_cast<int64_t>(GetFeatureMap());
}

}  // namespace base::android

DEFINE_JNI(BaseFeatureMap)
