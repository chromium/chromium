// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OPTIMIZATION_GUIDE_ANDROID_OPTIMIZATION_GUIDE_BRIDGE_H_
#define CHROME_BROWSER_OPTIMIZATION_GUIDE_ANDROID_OPTIMIZATION_GUIDE_BRIDGE_H_

#include <jni.h>

#include <cstdint>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/optimization_guide/android/jni_headers/OptimizationGuideBridge_shared_jni.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/optimization_guide/proto/push_notification.pb.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

class OptimizationGuideKeyedService;

namespace optimization_guide {
namespace android {

// The C++ counterpart to Java's OptimizationGuideBridge. Together, these
// classes expose OptimizationGuideKeyedService to Java.
class OptimizationGuideBridge {
 public:
  static std::vector<proto::HintNotificationPayload> GetCachedNotifications(
      proto::OptimizationType opt_type);
  static OptimizationTypeSet GetOptTypesWithPushNotifications();
  static OptimizationTypeSet GetOptTypesThatOverflowedPushNotifications();
  static void ClearCacheForOptimizationType(proto::OptimizationType opt_type);
  static void OnNotificationNotHandledByNative(
      proto::HintNotificationPayload notification);

  explicit OptimizationGuideBridge(
      OptimizationGuideKeyedService* optimization_guide_keyed_service);
  OptimizationGuideBridge(const OptimizationGuideBridge&) = delete;
  OptimizationGuideBridge& operator=(const OptimizationGuideBridge&) = delete;
  ~OptimizationGuideBridge();

  jni_zero::ScopedJavaLocalRef<JOptimizationGuideBridge> GetJavaObject();

  void RegisterOptimizationTypes(
      const std::vector<int32_t>& optimization_types);
  void CanApplyOptimization(
      const GURL& url,
      int32_t optimization_type,
      jni_zero::JavaRef<JOptimizationGuideBridge_OptimizationGuideCallback>
          java_callback);
  jni_zero::ScopedJavaLocalRef<JOptimizationGuideDecisionWithMetadata>
  CanApplyOptimizationSync(JNIEnv* env,
                           const GURL& url,
                           int32_t optimization_type);
  void CanApplyOptimizationOnDemand(
      JNIEnv* env,
      const std::vector<GURL>& urls,
      const std::vector<int32_t>& optimization_types,
      int32_t request_context,
      jni_zero::JavaRef<
          JOptimizationGuideBridge_OnDemandOptimizationGuideCallback>
          java_callback,
      jni_zero::JavaRef<JArray<int8_t>> request_context_metadata_serialized);
  void OnNewPushNotification(
      JNIEnv* env,
      jni_zero::JavaRef<JArray<int8_t>> j_encoded_notification);
  void OnDeferredStartup();

 private:
  raw_ptr<OptimizationGuideKeyedService> optimization_guide_keyed_service_;
  jni_zero::ScopedJavaGlobalRef<JOptimizationGuideBridge> java_ref_;
};

}  // namespace android
}  // namespace optimization_guide

#endif  // CHROME_BROWSER_OPTIMIZATION_GUIDE_ANDROID_OPTIMIZATION_GUIDE_BRIDGE_H_
