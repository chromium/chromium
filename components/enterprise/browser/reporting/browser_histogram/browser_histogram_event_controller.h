// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_
#define COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "components/enterprise/browser/reporting/browser_histogram/enterprise_reported_histograms_allowlist.h"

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

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  std::vector<std::string> allowlist_;
  bool active_ = false;
};

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_EVENT_CONTROLLER_H_
