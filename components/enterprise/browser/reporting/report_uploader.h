// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_UPLOADER_H_
#define COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_UPLOADER_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "components/enterprise/browser/reporting/report_generation_config.h"
#include "components/enterprise/browser/reporting/report_generator.h"
#include "components/enterprise/browser/reporting/report_request.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "net/base/backoff_entry.h"

namespace base {
class OneShotTimer;
}  // namespace base

namespace net {
class BackoffEntry;
}  // namespace net

namespace enterprise_reporting {

// A class that is responsible for uploading multiple requests and retrying in
// case of error.
// Requests will be sent one after another with shared retry count. However, a
// successful request will minus the retry count by one.
class ReportUploader {
 public:
  // Request upload result.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ReportStatus)
  enum ReportStatus {
    kSuccess = 0,
    kTransientError = 1,   // Report can't be uploaded due to transient error
                           // like network error or server side error.
    kPersistentError = 2,  // Report can't be uploaded due to persistent error
                           // like invalid dm token.
    kMaxValue = kPersistentError,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseCloudReportingUploadResult)

  // A callback to notify the upload result.
  using ReportCallback = base::OnceCallback<void(ReportStatus status)>;

  ReportUploader(policy::CloudPolicyClient* client,
                 int maximum_number_of_retries);

  ReportUploader(const ReportUploader&) = delete;
  ReportUploader& operator=(const ReportUploader&) = delete;

  virtual ~ReportUploader();

  // Sets a list of requests and upload it. Request will be uploaded one after
  // another.
  virtual void SetRequestAndUpload(const ReportGenerationConfig& config,
                                   ReportRequestQueue requests,
                                   ReportCallback callback);

  // Schedules a retry using this uploader's backoff policy without sending an
  // upload request (for example, when fetching an attestation challenge failed
  // transiently). A listener must be registered via `SetListener()`. Clears any
  // queued requests and notifies `listener_` via `OnReportWillRetry(config)`
  // when the backoff expires. Once retries are exhausted, runs `callback` with
  // `kTransientError` before returning, and records the upload result metric
  // only if `has_attempted_upload` is true, meaning the current report cycle
  // already sent an upload.
  void ScheduleRetry(const ReportGenerationConfig& config,
                     bool has_attempted_upload,
                     ReportCallback callback);

  class Listener {
   public:
    virtual ~Listener() = default;

    // Called when a retry's backoff expires, after a failed upload or a
    // `ScheduleRetry()` call. The listener is responsible for resending the
    // request by calling `SetRequestAndUpload` again (or `ScheduleRetry` if a
    // prerequisite step failed transiently).
    virtual void OnReportWillRetry(const ReportGenerationConfig& config) = 0;
  };

  void SetListener(Listener* listener);
  // Removes `listener` when its report cycle ends, and stops any pending retry.
  void RemoveListener(Listener* listener);
  bool HasListener(Listener* listener) const;

  void NotifyReportWillRetry(const ReportGenerationConfig& config);

  // Overrides the backoff policy used for retrying requests. If nullptr is
  // passed, the default policy is restored.
  static void SetBackoffPolicyForTesting(
      const net::BackoffEntry::Policy* backoff_policy);

 private:
  // Uploads the first request in the queue.
  void Upload();

  // Decides retry behavior based on CloudPolicyClient's status for the current
  // request. Or move to the next request.
  void OnRequestFinished(policy::CloudPolicyClient::Result result);

  // Retries the first request in the queue.
  void Retry();
  void OnRetryTimerFired();
  bool HasRetriedTooOften();

  // Records the final upload result metric (unless `record_metric` is false,
  // e.g. for an empty queue) and notifies the upload result.
  void SendResponse(ReportStatus status, bool record_metric = true);

  // Moves to the next request if exist, or notifies the accomplishments.
  void NextRequest();

  raw_ptr<policy::CloudPolicyClient> client_;
  ReportCallback callback_;
  ReportRequestQueue requests_;
  ReportGenerationConfig config_;

  net::BackoffEntry backoff_entry_;
  base::OneShotTimer backoff_request_timer_;
  const int maximum_number_of_retries_;
  raw_ptr<Listener> listener_ = nullptr;
  // True once the current report cycle has sent an upload. Set by `Upload()`
  // and taken from the caller by `ScheduleRetry()`. Reset when the cycle ends,
  // in `SendResponse()` or `RemoveListener()`. Exhausting retries before any
  // upload skips the upload result metric, and the first upload of each cycle
  // records its size.
  bool has_attempted_upload_ = false;

  base::WeakPtrFactory<ReportUploader> weak_ptr_factory_{this};
};

enum ReportResponseMetricsStatus {
  kSuccess = 0,
  kNetworkError = 1,
  kTemporaryServerError = 2,
  kDDSConcurrencyError = 3,
  kRequestTooLargeError = 4,
  kOtherError = 5,
  kMaxValue = kOtherError,
};

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_UPLOADER_H_
