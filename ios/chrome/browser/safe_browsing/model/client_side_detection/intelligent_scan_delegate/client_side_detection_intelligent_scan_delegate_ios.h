// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_IOS_H_
#define IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_IOS_H_

#import "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate_base.h"

class PrefService;

namespace optimization_guide {
class RemoteModelExecutor;
}  // namespace optimization_guide

namespace safe_browsing {

// Client Side Detection iOS implementation of `IntelligentScanDelegate`.
class ClientSideDetectionIntelligentScanDelegateIOS
    : public IntelligentScanDelegateBase {
 public:
  ClientSideDetectionIntelligentScanDelegateIOS(
      PrefService& pref,
      optimization_guide::RemoteModelExecutor* remote_model_executor);
  ~ClientSideDetectionIntelligentScanDelegateIOS() override;

  ClientSideDetectionIntelligentScanDelegateIOS(
      const ClientSideDetectionIntelligentScanDelegateIOS&) = delete;
  ClientSideDetectionIntelligentScanDelegateIOS& operator=(
      const ClientSideDetectionIntelligentScanDelegateIOS&) = delete;

 protected:
  // IntelligentScanDelegateBase:
  int GetServerModelVersion() const override;
  bool ShouldRequestIntelligentScanForPlatformTrigger(
      const ClientPhishingRequest& verdict) const override;
};

}  // namespace safe_browsing

#endif  // IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_IOS_H_
