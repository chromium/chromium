// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_UPDATE_CLIENT_METRICS_H_
#define COMPONENTS_UPDATE_CLIENT_UPDATE_CLIENT_METRICS_H_

#include <stdint.h>

#include <string>

#include "base/time/time.h"
#include "components/update_client/crx_downloader.h"

namespace update_client::metrics {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(UrlFetcherResumeOutcome)
enum class UrlFetcherResumeOutcome {
  kFreshDownload = 0,
  kResumed206 = 1,
  kRestarted200 = 2,
  kRangeMismatch416 = 3,
  kCachePurged = 4,
  kAlreadyComplete416 = 5,
  kMaxValue = kAlreadyComplete416,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/others/enums.xml:UpdateClientUrlFetcherResumeOutcome)

void RecordCRXDownloadTime(base::TimeDelta time, const std::string& app_id);

void RecordCRXUnzipTime(base::TimeDelta time, const std::string& app_id);

void RecordCupValidationResult(bool valid);

void RecordCupValidationTime(base::TimeDelta time);

// Records the outcome of a single download attempt made by one of the
// downloaders in the CrxDownloader chain, keyed by the downloader which made
// the attempt: the result, the download time if it succeeded, and the failure
// time if it failed, plus the error for the Windows background downloaders.
void RecordCrxDownloadAttempt(const CrxDownloader::DownloadMetrics& metrics);

// Records which downloader in the CrxDownloader chain produced the file, or
// `kNone` if every downloader failed. Recorded once per download, after all
// attempts have completed.
void RecordCrxDownloadFinalDownloader(
    CrxDownloader::DownloadMetrics::Downloader downloader);

// Records how a partial-cache-eligible `UrlFetcherDownloader` attempt resolved.
void RecordUrlFetcherResumeOutcome(UrlFetcherResumeOutcome outcome);

// Records cached bytes reused in a resumed (206) or already-complete (416)
// `UrlFetcherDownloader` attempt. Ignores non-positive `resumed_bytes`.
void RecordUrlFetcherResumedBytes(int64_t resumed_bytes);

}  // namespace update_client::metrics

#endif  // COMPONENTS_UPDATE_CLIENT_UPDATE_CLIENT_METRICS_H_
