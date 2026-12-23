// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/report_uploader.h"

#include <utility>

#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/enterprise/browser/reporting/report_generation_config.h"
#include "components/enterprise/browser/reporting/report_type.h"
#include "components/enterprise/browser/reporting/report_util.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/proto/device_management_backend.pb.h"

namespace em = enterprise_management;

namespace enterprise_reporting {
namespace {

void RecordReportResponseMetrics(ReportResponseMetricsStatus status) {
  base::UmaHistogramEnumeration("Enterprise.CloudReportingResponse", status);
}

void RecordReportUploadResultMetric(const ReportGenerationConfig& config,
                                    ReportUploader::ReportStatus status) {
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"Enterprise.CloudReporting.ReportUploadResult.",
           GetReportTypeMetricSuffix(config.report_type),
           GetSecuritySignalsModeMetricSuffix(config.security_signals_mode)}),
      status);
}

enum class EnterpriseCloudReportingPolicyStatus {
  kNoPolicySet = 0,
  kUserCloudPolicySetOnly = 1,
  kOtherPolicySetOnly = 2,
  kBothPolicySet = 3,
  kMaxValue = kBothPolicySet
};

void RecordProfilePolicyStatus(const em::ChromeProfileReportRequest& request,
                               SecuritySignalsMode security_signals_mode) {
  if (!request.has_browser_report() ||
      request.browser_report().chrome_user_profile_infos_size() == 0) {
    return;
  }
  DCHECK_EQ(request.browser_report().chrome_user_profile_infos_size(), 1);

  bool has_user_cloud_policy = false;
  bool has_other_policy = false;

  const auto& profile_info =
      request.browser_report().chrome_user_profile_infos(0);
  for (const auto& policy : profile_info.chrome_policies()) {
    if (policy.source() == em::Policy_PolicySource_SOURCE_MERGED) {
      for (const auto& conflict : policy.conflicts()) {
        if (conflict.source() == em::Policy_PolicySource_SOURCE_CLOUD &&
            conflict.scope() == em::Policy_PolicyScope_SCOPE_USER) {
          has_user_cloud_policy = true;
        } else {
          has_other_policy = true;
        }
      }
    } else {
      if (policy.source() == em::Policy_PolicySource_SOURCE_CLOUD &&
          policy.scope() == em::Policy_PolicyScope_SCOPE_USER) {
        has_user_cloud_policy = true;
      } else {
        has_other_policy = true;
      }
    }
    if (has_user_cloud_policy && has_other_policy) {
      break;
    }
  }

  EnterpriseCloudReportingPolicyStatus status;
  if (has_user_cloud_policy && has_other_policy) {
    status = EnterpriseCloudReportingPolicyStatus::kBothPolicySet;
  } else if (has_user_cloud_policy) {
    status = EnterpriseCloudReportingPolicyStatus::kUserCloudPolicySetOnly;
  } else if (has_other_policy) {
    status = EnterpriseCloudReportingPolicyStatus::kOtherPolicySetOnly;
  } else {
    status = EnterpriseCloudReportingPolicyStatus::kNoPolicySet;
  }

  std::string mode_str;
  switch (security_signals_mode) {
    case SecuritySignalsMode::kNoSignals:
      mode_str = "NoSignals";
      break;
    case SecuritySignalsMode::kSignalsAttached:
      mode_str = "SignalsAttached";
      break;
    case SecuritySignalsMode::kSignalsOnly:
      mode_str = "SignalsOnly";
      break;
  }

  base::UmaHistogramEnumeration(
      "Enterprise.CloudReportingPolicyStatus.Profile." + mode_str, status);
  base::UmaHistogramCounts100(
      "Enterprise.CloudReportingProfileCount.Profile." + mode_str,
      request.browser_report().chrome_user_profile_infos_size());
}

const net::BackoffEntry::Policy* g_backoff_policy_for_testing = nullptr;

}  // namespace

// static
void ReportUploader::SetBackoffPolicyForTesting(  // IN-TEST
    const net::BackoffEntry::Policy* backoff_policy) {
  g_backoff_policy_for_testing = backoff_policy;
}

ReportUploader::ReportUploader(policy::CloudPolicyClient* client,
                               int maximum_number_of_retries)
    : client_(client),
      backoff_entry_(g_backoff_policy_for_testing
                         ? g_backoff_policy_for_testing
                         : &kDefaultReportUploadBackoffPolicy),
      maximum_number_of_retries_(maximum_number_of_retries) {}
ReportUploader::~ReportUploader() {
  CHECK(!listener_);
}

void ReportUploader::SetRequestAndUpload(const ReportGenerationConfig& config,
                                         ReportRequestQueue requests,
                                         ReportCallback callback) {
  config_ = config;
  requests_ = std::move(requests);
  callback_ = std::move(callback);
  Upload();
}

void ReportUploader::ScheduleRetry(const ReportGenerationConfig& config,
                                   bool has_attempted_upload,
                                   ReportCallback callback) {
  CHECK(listener_);
  config_ = config;
  requests_ = ReportRequestQueue();
  callback_ = std::move(callback);
  has_attempted_upload_ = has_attempted_upload;
  Retry();
}

void ReportUploader::Upload() {
  if (requests_.empty()) {
    // Skip metrics because no upload was attempted for an empty queue.
    SendResponse(ReportStatus::kSuccess, /*record_metric=*/false);
    return;
  }

  auto callback = base::BindRepeating(&ReportUploader::OnRequestFinished,
                                      weak_ptr_factory_.GetWeakPtr());

  if ((backoff_entry_.failure_count() == 0 || !has_attempted_upload_) &&
      !requests_.empty()) {
    size_t request_size = 0;
    switch (config_.report_type) {
      case ReportType::kBrowser:
      case ReportType::kBrowserVersion:
        request_size =
            requests_.front()->GetDeviceReportRequest().ByteSizeLong();
        break;
      case ReportType::kProfileReport:
        request_size =
            requests_.front()->GetChromeProfileReportRequest().ByteSizeLong();
        break;
    }
    base::UmaHistogramMemoryKB(
        base::StrCat({"Enterprise.CloudReportingRequestSize.",
                      GetReportTypeMetricSuffix(config_.report_type)}),
        request_size / 1024);
  }
  has_attempted_upload_ = true;

  switch (config_.report_type) {
    case ReportType::kBrowser:
    case ReportType::kBrowserVersion: {
      auto request = std::make_unique<ReportRequest::DeviceReportRequestProto>(
          requests_.front()->GetDeviceReportRequest());
      // Because MessageLite does not support DebugMessage(), print
      // serialize string for debugging purposes. It's a non-human-friendly
      // binary string but still provide useful information.
      VLOG(2) << "Uploading report: " << request->SerializeAsString();

#if BUILDFLAG(IS_CHROMEOS)
      client_->UploadChromeOsUserReport(std::move(request),
                                        std::move(callback));
#else
      client_->UploadChromeDesktopReport(std::move(request),
                                         std::move(callback));
#endif
      break;
    }
    case ReportType::kProfileReport: {
      auto request = std::make_unique<em::ChromeProfileReportRequest>(
          requests_.front()->GetChromeProfileReportRequest());
      VLOG(2) << "Uploading report: " << request->SerializeAsString();

      if (config_.security_signals_mode != SecuritySignalsMode::kNoSignals) {
        VLOG_POLICY(1, REPORTING)
            << "Uploading profile report with signals mode "
            << static_cast<int>(config_.security_signals_mode);
      }

      RecordProfilePolicyStatus(*request, config_.security_signals_mode);

      client_->UploadChromeProfileReport(
          config_.use_cookies, std::move(request), std::move(callback));
      break;
    }
  }
}

void ReportUploader::OnRequestFinished(
    policy::CloudPolicyClient::Result result) {
  if (result.IsClientNotRegisteredError()) {
    RecordReportResponseMetrics(ReportResponseMetricsStatus::kOtherError);
    SendResponse(ReportStatus::kPersistentError);
    return;
  }

  if (result.IsSuccess()) {
    NextRequest();
    RecordReportResponseMetrics(ReportResponseMetricsStatus::kSuccess);
    return;
  }

  switch (result.GetDMServerError()) {
    case policy::DM_STATUS_REQUEST_FAILED:  // network error
      RecordReportResponseMetrics(ReportResponseMetricsStatus::kNetworkError);
      Retry();
      break;
    case policy::DM_STATUS_TEMPORARY_UNAVAILABLE:  // 5xx server error
      RecordReportResponseMetrics(
          ReportResponseMetricsStatus::kTemporaryServerError);
      Retry();
      break;
    // DM_STATUS_SERVICE_DEVICE_ID_CONFLICT is caused by 409 conflict. It can
    // be caused by either device id conflict or DDS concur error which is
    // a database error. We only want to retry for the second case. However,
    // there is no way for us to tell difference right now so we will retry
    // regardless.
    case policy::DM_STATUS_SERVICE_TOO_MANY_REQUESTS:
      RecordReportResponseMetrics(
          ReportResponseMetricsStatus::kDDSConcurrencyError);
      Retry();
      break;
    case policy::DM_STATUS_REQUEST_TOO_LARGE:
      // Treats the REQUEST_TOO_LARGE error as a success upload. It's likely
      // a calculation error during request generating and there is nothing
      // can be done here.
      RecordReportResponseMetrics(
          ReportResponseMetricsStatus::kRequestTooLargeError);
      NextRequest();
      break;
    default:
      RecordReportResponseMetrics(ReportResponseMetricsStatus::kOtherError);
      SendResponse(ReportStatus::kPersistentError);
      break;
  }
}

void ReportUploader::SetListener(Listener* listener) {
  CHECK(!listener_);
  listener_ = listener;
}

void ReportUploader::RemoveListener(Listener* listener) {
  if (listener_ != listener) {
    CHECK(!listener_);
  }
  listener_ = nullptr;
  backoff_request_timer_.Stop();
  // The listener is removed when its report cycle ends, so the next cycle
  // starts without an upload.
  has_attempted_upload_ = false;
}

bool ReportUploader::HasListener(Listener* listener) const {
  return listener_ == listener;
}

void ReportUploader::Retry() {
  backoff_entry_.InformOfRequest(false);
  if (HasRetriedTooOften()) {
    SendResponse(ReportStatus::kTransientError,
                 /*record_metric=*/has_attempted_upload_);
    return;
  }
  backoff_request_timer_.Start(
      FROM_HERE, backoff_entry_.GetTimeUntilRelease(),
      base::BindOnce(&ReportUploader::OnRetryTimerFired,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ReportUploader::NotifyReportWillRetry(
    const ReportGenerationConfig& config) {
  if (listener_) {
    // The listener is responsible for resending the request by calling
    // `SetRequestAndUpload` again.
    Listener* listener = listener_;
    listener_ = nullptr;
    listener->OnReportWillRetry(config);
  }
}

void ReportUploader::OnRetryTimerFired() {
  if (!listener_) {
    Upload();
    return;
  }
  NotifyReportWillRetry(config_);
}

bool ReportUploader::HasRetriedTooOften() {
  return backoff_entry_.failure_count() > maximum_number_of_retries_;
}

void ReportUploader::SendResponse(ReportStatus status, bool record_metric) {
  if (record_metric) {
    // Record before invoking `callback_`, which may synchronously destroy
    // `this`.
    RecordReportUploadResultMetric(config_, status);
  }
  has_attempted_upload_ = false;
  listener_ = nullptr;
  if (callback_) {
    std::move(callback_).Run(status);
  }
}

void ReportUploader::NextRequest() {
  if (requests_.empty()) {
    // Skip metrics because the queue is already empty (nothing uploaded).
    SendResponse(ReportStatus::kSuccess, /*record_metric=*/false);
    return;
  }
  // We don't reset the backoff in case there are multiple requests in a row
  // and we don't start from 1 minute again.
  backoff_entry_.InformOfRequest(true);
  requests_.pop();
  if (requests_.empty()) {
    SendResponse(ReportStatus::kSuccess);
  } else {
    Upload();
  }
}

}  // namespace enterprise_reporting
