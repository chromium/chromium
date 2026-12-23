// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SUBSCRIPTION_ELIGIBILITY_ANDROID_SUBSCRIPTION_ELIGIBILITY_SERVICE_BRIDGE_H_
#define CHROME_BROWSER_SUBSCRIPTION_ELIGIBILITY_ANDROID_SUBSCRIPTION_ELIGIBILITY_SERVICE_BRIDGE_H_

#include <string>

#include "base/containers/flat_set.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/subscription_eligibility/jni_headers/SubscriptionEligibilityService_shared_jni.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace subscription_eligibility {

// JNI bridge to surface SubscriptionEligibilityService to Java.
class SubscriptionEligibilityServiceBridge
    : public SubscriptionEligibilityService::Observer {
 public:
  SubscriptionEligibilityServiceBridge(
      jni_zero::JavaRef<JSubscriptionEligibilityService> java_ref,
      SubscriptionEligibilityService* service);

  SubscriptionEligibilityServiceBridge(
      const SubscriptionEligibilityServiceBridge&) = delete;
  SubscriptionEligibilityServiceBridge& operator=(
      const SubscriptionEligibilityServiceBridge&) = delete;

  ~SubscriptionEligibilityServiceBridge() override;

  // Called from Java.
  void Destroy();
  int32_t GetAiSubscriptionTier();

 private:
  // SubscriptionEligibilityService::Observer:
  void OnAiSubscriptionTierUpdated(int32_t new_subscription_tier) override;
  void OnSubscriptionBenefitsUpdated(
      const base::flat_set<std::string>& subscription_benefits) override;

  jni_zero::ScopedJavaGlobalRef<JSubscriptionEligibilityService> java_ref_;
  base::WeakPtr<SubscriptionEligibilityService> service_;
};

}  // namespace subscription_eligibility

#endif  // CHROME_BROWSER_SUBSCRIPTION_ELIGIBILITY_ANDROID_SUBSCRIPTION_ELIGIBILITY_SERVICE_BRIDGE_H_
