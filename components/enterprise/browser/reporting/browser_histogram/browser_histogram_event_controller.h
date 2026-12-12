// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_
#define COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/statistics_recorder.h"
#include "base/sequence_checker.h"
#include "base/timer/timer.h"
#include "components/enterprise/browser/reporting/browser_histogram/enterprise_reported_histograms_allowlist.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"

namespace base {
class HistogramSamples;
}  // namespace base

namespace chrome::cros::reporting::proto {
class Event;
}  // namespace chrome::cros::reporting::proto

namespace enterprise_reporting {

// Cross-platform controller that observes an allowlisted set of UMA histograms
// when enterprise reporting is active, accumulates sample deltas in memory
// independently of consumer UMA opt-in state, and periodically encodes and
// uploads `BrowserHistogramEvent` protos via an embedder-supplied callback.
class BrowserHistogramEventController {
 public:
  using UploadDoneCallback =
      base::OnceCallback<void(policy::CloudPolicyClient::Result)>;
  using UploadCallback = base::RepeatingCallback<void(
      ::chrome::cros::reporting::proto::Event event,
      UploadDoneCallback done_callback)>;

  explicit BrowserHistogramEventController(
      UploadCallback upload_callback,
      base::span<const std::string_view> allowlist =
          kEnterpriseReportedHistograms);

  BrowserHistogramEventController(const BrowserHistogramEventController&) =
      delete;
  BrowserHistogramEventController& operator=(
      const BrowserHistogramEventController&) = delete;

  ~BrowserHistogramEventController();

  // Enables or disables histogram observation and the periodic upload timer.
  // Disabling immediately stops observation and clears accumulated samples.
  void SetActive(bool active);
  bool IsActive() const;

  bool HasPendingHistograms() const;
  size_t PendingHistogramCountForTesting() const;
  const base::HistogramSamples* GetPendingSamplesForTesting(
      std::string_view histogram_name) const;

  // Encodes and dispatches all accumulated histogram deltas immediately.
  // Returns true if a non-empty `BrowserHistogramEvent` was passed to
  // `upload_callback_`.
  bool Flush(UploadDoneCallback done_callback = base::DoNothing());

 private:
  struct AccumulatedHistogram {
    AccumulatedHistogram(std::string name,
                         std::unique_ptr<base::HistogramSamples> samples);
    AccumulatedHistogram(AccumulatedHistogram&&) noexcept;
    AccumulatedHistogram& operator=(AccumulatedHistogram&&) noexcept;
    ~AccumulatedHistogram();

    std::string name;
    std::unique_ptr<base::HistogramSamples> samples;
  };

  void OnSample(std::string_view histogram_name,
                uint64_t name_hash,
                base::HistogramBase::Sample32 sample);
  void ScheduleNextUpload();
  void OnUploadTimerFired();
  void OnUploadCompleted(UploadDoneCallback done_callback,
                         policy::CloudPolicyClient::Result result);

  SEQUENCE_CHECKER(sequence_checker_);

  UploadCallback upload_callback_;
  std::vector<std::string> allowlist_;
  bool active_ = false;
  std::vector<
      std::unique_ptr<base::StatisticsRecorder::ScopedHistogramSampleObserver>>
      observers_;
  base::flat_map<uint64_t, AccumulatedHistogram> accumulated_samples_;
  base::OneShotTimer upload_timer_;

  base::WeakPtrFactory<BrowserHistogramEventController> weak_factory_{this};
};

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_
