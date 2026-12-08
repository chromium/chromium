// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_desktop.h"

#include "base/feature_list.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"

namespace safe_browsing {

ClientSideDetectionIntelligentScanDelegateDesktop::
    ClientSideDetectionIntelligentScanDelegateDesktop(
        PrefService& pref,
        optimization_guide::RemoteModelExecutor* remote_model_executor)
    : IntelligentScanDelegateBase(pref, remote_model_executor) {}

ClientSideDetectionIntelligentScanDelegateDesktop::
    ~ClientSideDetectionIntelligentScanDelegateDesktop() = default;

int ClientSideDetectionIntelligentScanDelegateDesktop::GetServerModelVersion()
    const {
  // Server model does not return model version. Check the rollout feature flag
  // to set the model version.
  return base::FeatureList::IsEnabled(
             kClientSideDetectionServerModelRolloutDesktop)
             ? kClientSideDetectionServerModelRolloutVersionDesktop.Get()
             : IntelligentScanResult::kDefaultServerModelVersion;
}

bool ClientSideDetectionIntelligentScanDelegateDesktop::
    ShouldRequestIntelligentScanForPlatformTrigger(
        const ClientPhishingRequest& verdict) const {
  return verdict.client_side_detection_type() ==
         ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED;
}

}  // namespace safe_browsing
