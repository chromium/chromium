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
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/statistics_recorder.h"
#include "base/sequence_checker.h"
#include "components/enterprise/browser/reporting/browser_histogram/enterprise_reported_histograms_allowlist.h"

namespace base {
class HistogramSamples;
}  // namespace base

namespace enterprise_reporting {

// Cross-platform controller that observes an allowlisted set of UMA histograms
// when enterprise reporting is active, accumulates sample deltas in memory
// independently of consumer UMA opt-in state, and periodically encodes and
// uploads `BrowserHistogramEvent` protos.
class BrowserHistogramEventController {
 public:
  explicit BrowserHistogramEventController(
      base::span<const std::string_view> allowlist =
          kEnterpriseReportedHistograms);

  BrowserHistogramEventController(const BrowserHistogramEventController&) =
      delete;
  BrowserHistogramEventController& operator=(
      const BrowserHistogramEventController&) = delete;

  ~BrowserHistogramEventController();

  void SetActive(bool active);
  bool IsActive() const;

  bool HasPendingHistograms() const;
  size_t PendingHistogramCountForTesting() const;
  const base::HistogramSamples* GetPendingSamplesForTesting(
      std::string_view histogram_name) const;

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

  SEQUENCE_CHECKER(sequence_checker_);

  std::vector<std::string> allowlist_;
  bool active_ = false;
  std::vector<
      std::unique_ptr<base::StatisticsRecorder::ScopedHistogramSampleObserver>>
      observers_;
  base::flat_map<uint64_t, AccumulatedHistogram> accumulated_samples_;

  base::WeakPtrFactory<BrowserHistogramEventController> weak_factory_{this};
};

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_
