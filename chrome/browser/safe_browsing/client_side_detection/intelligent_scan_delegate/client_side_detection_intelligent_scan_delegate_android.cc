// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_android.h"

#include "base/feature_list.h"
#include "components/safe_browsing/core/common/features.h"

namespace safe_browsing {

ClientSideDetectionIntelligentScanDelegateAndroid::
    ClientSideDetectionIntelligentScanDelegateAndroid(
        PrefService& pref,
        optimization_guide::RemoteModelExecutor* remote_model_executor)
    : IntelligentScanDelegateBase(pref, remote_model_executor) {}

ClientSideDetectionIntelligentScanDelegateAndroid::
    ~ClientSideDetectionIntelligentScanDelegateAndroid() = default;

int ClientSideDetectionIntelligentScanDelegateAndroid::GetServerModelVersion()
    const {
  // Server model does not return model version. Check the rollout feature flag
  // to set the model version.
  return base::FeatureList::IsEnabled(
             kClientSideDetectionServerModelRolloutAndroid)
             ? kClientSideDetectionServerModelRolloutVersionAndroid.Get()
             : IntelligentScanResult::kDefaultServerModelVersion;
}

bool ClientSideDetectionIntelligentScanDelegateAndroid::
    ShouldRequestIntelligentScanForPlatformTrigger(
        const ClientPhishingRequest& verdict) const {
  return false;
}

}  // namespace safe_browsing
