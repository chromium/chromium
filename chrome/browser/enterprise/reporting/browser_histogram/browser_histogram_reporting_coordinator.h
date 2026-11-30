// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_REPORTING_COORDINATOR_H_
#define CHROME_BROWSER_ENTERPRISE_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_REPORTING_COORDINATOR_H_

#include <string_view>

#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"

class PrefService;
class ProfileManager;

namespace enterprise_reporting {

// `//chrome/browser` coordinator that owns `BrowserHistogramEventController`
// and wires it to Chrome policy, profile, and browser lifecycle state.
// `local_state` and `profile_manager` are not kept beyond the constructor at
// the moment and can be nullptr.
class BrowserHistogramReportingCoordinator {
 public:
  BrowserHistogramReportingCoordinator(PrefService* local_state,
                                       ProfileManager* profile_manager);
  BrowserHistogramReportingCoordinator(
      PrefService* local_state,
      ProfileManager* profile_manager,
      base::span<const std::string_view> allowlist);

  BrowserHistogramReportingCoordinator(
      const BrowserHistogramReportingCoordinator&) = delete;
  BrowserHistogramReportingCoordinator& operator=(
      const BrowserHistogramReportingCoordinator&) = delete;

  ~BrowserHistogramReportingCoordinator();

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  BrowserHistogramEventController controller_;
};

}  // namespace enterprise_reporting

#endif  // CHROME_BROWSER_ENTERPRISE_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_REPORTING_COORDINATOR_H_
