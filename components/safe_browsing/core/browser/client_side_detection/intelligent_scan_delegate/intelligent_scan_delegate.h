// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAFE_BROWSING_CORE_BROWSER_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_INTELLIGENT_SCAN_DELEGATE_H_
#define COMPONENTS_SAFE_BROWSING_CORE_BROWSER_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_INTELLIGENT_SCAN_DELEGATE_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/unguessable_token.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"

namespace safe_browsing {

class ClientPhishingRequest;

// Delegate for handling intelligent scanning from Client Side Detection.
class IntelligentScanDelegate : public KeyedService {
 public:
  // The model type that the client uses to perform intelligent scan.
  enum class ModelType {
    kNotSupportedOnDevice = 0,
    kNotSupportedServerSide = 1,
    kOnDevice = 2,
    kServerSide = 3,
  };

  // Represents the result of an intelligent scan.
  struct IntelligentScanResult {
    static constexpr int kModelVersionUnavailable = -1;
    // Magic number for the default server model version.
    static constexpr int kDefaultServerModelVersion = 1000;
    static IntelligentScanResult Success(
        std::string brand,
        std::string intent,
        int model_version,
        ModelType model_type,
        std::optional<float> scam_score = std::nullopt);
    static IntelligentScanResult Failure(
        int model_version,
        ModelType model_type,
        IntelligentScanInfo::NoInfoReason no_info_reason);

    IntelligentScanResult();
    IntelligentScanResult(const IntelligentScanResult& other);
    IntelligentScanResult& operator=(const IntelligentScanResult& other);

    std::string brand;
    std::string intent;
    std::optional<float> scam_score;
    int model_version;
    bool execution_success;
    ModelType model_type;
    IntelligentScanInfo::NoInfoReason no_info_reason;
  };
  using IntelligentScanDoneCallback =
      base::OnceCallback<void(IntelligentScanResult)>;

  // Returns whether intelligent scan is available for the given model type.
  static bool IsIntelligentScanAvailable(ModelType model_type);

  ~IntelligentScanDelegate() override = default;

  // Determines if an intelligent scan should be requested based on the
  // verdict. Called from Client Side Detection.
  virtual bool ShouldRequestIntelligentScan(ClientPhishingRequest* verdict) = 0;
  // Returns the model type that the client uses to perform intelligent scan.
  // Also logs failed eligibility reason histograms if
  // |log_failed_eligibility_reason| is true.
  virtual ModelType GetIntelligentScanModelType(
      bool log_failed_eligibility_reason) = 0;
  // Returns whether the daily quota for server-side intelligent scans has been
  // reached. Implementations that do not enforce a daily quota return false.
  // May prune expired quota timestamps (hence non-const), and must not emit
  // inquiry-time UMA histograms.
  virtual bool IsAtIntelligentScanQuota();
  // Gets the intelligent scan result. The callback
  // will return an empty optional if intelligent scan is not available.
  // Returns a token that can be used to cancel the request. The token will be
  // std::nullopt in case the inquiry fails immediately without start.
  virtual std::optional<base::UnguessableToken> StartIntelligentScan(
      std::string rendered_texts,
      std::string url,
      std::optional<std::string> tab_screenshot,
      IntelligentScanDoneCallback callback) = 0;
  // Cancels a specific intelligent scan request. If the |scan_id| is
  // ongoing, it will return true, and false otherwise.
  virtual bool CancelIntelligentScan(const base::UnguessableToken& scan_id) = 0;
  // Determines if a CSD scam warning should be shown based on the intelligent
  // scan verdict.
  virtual bool ShouldShowScamWarning(
      std::optional<IntelligentScanVerdict> verdict) = 0;
  // Called when a CSD scam warning is shown based on an intelligent scan
  // verdict. Records warning-shown quota metrics and refunds the consumed scan
  // quota.
  virtual void OnScamWarningShown() {}
  // Refunds the most recent consumed intelligent scan quota entry without
  // recording scam-warning-shown metrics (for example, when a scam verdict
  // warning is suppressed because the origin was already bypassed).
  virtual void RefundIntelligentScanQuota() {}
};

}  // namespace safe_browsing

#endif  // COMPONENTS_SAFE_BROWSING_CORE_BROWSER_CLIENT_SIDE_DETECTION_INTELLIGENT_SCAN_DELEGATE_INTELLIGENT_SCAN_DELEGATE_H_
