// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAFE_BROWSING_CORE_BROWSER_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_INTELLIGENT_SCAN_DELEGATE_BASE_H_
#define COMPONENTS_SAFE_BROWSING_CORE_BROWSER_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_INTELLIGENT_SCAN_DELEGATE_BASE_H_

#include <memory>
#include <optional>
#include <string>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/unguessable_token.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"

class PrefService;

namespace optimization_guide {
class RemoteModelExecutor;
}  // namespace optimization_guide

namespace safe_browsing {

// Shared server-side implementation of IntelligentScanDelegate. Manages
// intelligent scan inquiries, daily scan quota tracking, Enhanced Safe
// Browsing preference observation, and server-side model execution via
// OptimizationGuide's RemoteModelExecutor.
class IntelligentScanDelegateBase : public IntelligentScanDelegate {
 public:
  IntelligentScanDelegateBase(
      PrefService& pref,
      optimization_guide::RemoteModelExecutor* remote_model_executor);
  ~IntelligentScanDelegateBase() override;

  IntelligentScanDelegateBase(const IntelligentScanDelegateBase&) = delete;
  IntelligentScanDelegateBase& operator=(const IntelligentScanDelegateBase&) =
      delete;

  // IntelligentScanDelegate:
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
  void RefundIntelligentScanQuota() override;

  // KeyedService:
  void Shutdown() override;

  int GetAliveInquiryCountForTesting() const {
    return static_cast<int>(inquiries_.size());
  }

 protected:
  // Returns the server model version to report in IntelligentScanResult.
  virtual int GetServerModelVersion() const = 0;

  // Called by ShouldRequestIntelligentScan() after killswitch, Enhanced Safe
  // Browsing, and shared trigger checks fail, allowing platforms to opt in
  // additional ClientSideDetectionType triggers (e.g., keyboard lock on
  // Desktop).
  virtual bool ShouldRequestIntelligentScanForPlatformTrigger(
      const ClientPhishingRequest& verdict) const = 0;

 private:
  class Inquiry;

  void OnPrefsUpdated();
  void ResetAllInquiries();

  // Functions related to intelligent scan quota:
  // Returns true if we have reached the quota limit. Also clears expired
  // timestamps.
  bool IsAtIntelligentScanQuota();
  void AddIntelligentScanQuota();

  const raw_ref<PrefService> pref_;
  // Used for server-side model execution. May be null after shutdown.
  raw_ptr<optimization_guide::RemoteModelExecutor> remote_model_executor_;
  base::flat_map<base::UnguessableToken, std::unique_ptr<Inquiry>> inquiries_;
  PrefChangeRegistrar pref_change_registrar_;
  const bool is_feature_enabled_;
};

}  // namespace safe_browsing

#endif  // COMPONENTS_SAFE_BROWSING_CORE_BROWSER_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_INTELLIGENT_SCAN_DELEGATE_BASE_H_
