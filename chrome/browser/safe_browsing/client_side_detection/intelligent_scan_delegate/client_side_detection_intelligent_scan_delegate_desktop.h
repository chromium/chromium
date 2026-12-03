// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_DESKTOP_H_
#define CHROME_BROWSER_SAFE_BROWSING_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_DESKTOP_H_

#include <memory>

#include "base/containers/flat_map.h"
#include "base/unguessable_token.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"

class PrefService;

namespace safe_browsing {

// Client Side Detection Desktop implementation of IntelligentScanDelegate.
// TODO(b/546066852): Refactor common logic between Desktop & Android delegate
// into IntelligentScanDelegate
class ClientSideDetectionIntelligentScanDelegateDesktop
    : public IntelligentScanDelegate {
 public:
  ClientSideDetectionIntelligentScanDelegateDesktop(
      PrefService& pref,
      optimization_guide::RemoteModelExecutor* remote_model_executor);
  ~ClientSideDetectionIntelligentScanDelegateDesktop() override;

  ClientSideDetectionIntelligentScanDelegateDesktop(
      const ClientSideDetectionIntelligentScanDelegateDesktop&) = delete;
  ClientSideDetectionIntelligentScanDelegateDesktop& operator=(
      const ClientSideDetectionIntelligentScanDelegateDesktop&) = delete;

  // IntelligentScanDelegate implementation.
  bool ShouldRequestIntelligentScan(ClientPhishingRequest* verdict) override;
  ModelType GetIntelligentScanModelType(
      bool log_failed_eligibility_reason) override;
  std::optional<base::UnguessableToken> StartIntelligentScan(
      std::string rendered_texts,
      std::string url,
      std::optional<std::string> tab_screenshot,
      IntelligentScanDoneCallback callback) override;
  bool CancelIntelligentScan(const base::UnguessableToken& scan_id) override;
  bool ShouldShowScamWarning(
      std::optional<IntelligentScanVerdict> verdict) override;
  void OnScamWarningShown() override;

  // KeyedService implementation.
  void Shutdown() override;

  int GetAliveInquiryCountForTesting() { return inquiries_.size(); }

 private:
  class Inquiry;
  void OnPrefsUpdated();

  bool ResetAllInquiries();

  // Functions related to intelligent scan quota:
  // Returns true if we have reached the quota limit. Also clears the expired
  // timestamps.
  bool IsAtIntelligentScanQuota();
  void AddIntelligentScanQuota();
  void RemoveLastIntelligentScanQuota();

  base::flat_map<base::UnguessableToken, std::unique_ptr<Inquiry>> inquiries_;

  const raw_ref<PrefService> pref_;
  // This object is for server-side model execution. It may be null after
  // shutdown.
  raw_ptr<optimization_guide::RemoteModelExecutor> remote_model_executor_;

  // PrefChangeRegistrar used to track when the enhanced protection state
  // changes.
  PrefChangeRegistrar pref_change_registrar_;

  const bool is_feature_enabled_;
};

}  // namespace safe_browsing

#endif  // CHROME_BROWSER_SAFE_BROWSING_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_DESKTOP_H_
