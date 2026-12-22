// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_ios.h"

#import "base/feature_list.h"
#import "components/safe_browsing/core/common/features.h"

namespace safe_browsing {

#pragma mark - Public

ClientSideDetectionIntelligentScanDelegateIOS::
    ClientSideDetectionIntelligentScanDelegateIOS(
        PrefService& pref,
        optimization_guide::RemoteModelExecutor* remote_model_executor)
    : IntelligentScanDelegateBase(pref, remote_model_executor) {}

ClientSideDetectionIntelligentScanDelegateIOS::
    ~ClientSideDetectionIntelligentScanDelegateIOS() = default;

#pragma mark - IntelligentScanDelegateBase

int ClientSideDetectionIntelligentScanDelegateIOS::GetServerModelVersion()
    const {
  // Server model does not return model version. Check the rollout feature flag
  // to set the model version.
  return base::FeatureList::IsEnabled(kClientSideDetectionServerModelRolloutIos)
             ? kClientSideDetectionServerModelRolloutVersionIos.Get()
             : IntelligentScanResult::kDefaultServerModelVersion;
}

bool ClientSideDetectionIntelligentScanDelegateIOS::
    ShouldRequestIntelligentScanForPlatformTrigger(
        const ClientPhishingRequest& verdict) const {
  return false;
}

}  // namespace safe_browsing
