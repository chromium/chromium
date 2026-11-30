// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/reporting/browser_histogram/browser_histogram_reporting_coordinator.h"

#include <string_view>

#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"
#include "components/enterprise/browser/reporting/browser_histogram/enterprise_reported_histograms_allowlist.h"

namespace enterprise_reporting {

BrowserHistogramReportingCoordinator::BrowserHistogramReportingCoordinator(
    PrefService* local_state,
    ProfileManager* profile_manager)
    : BrowserHistogramReportingCoordinator(local_state,
                                           profile_manager,
                                           kEnterpriseReportedHistograms) {}

BrowserHistogramReportingCoordinator::BrowserHistogramReportingCoordinator(
    PrefService* /*local_state*/,
    ProfileManager* /*profile_manager*/,
    base::span<const std::string_view> allowlist)
    : controller_(allowlist) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

BrowserHistogramReportingCoordinator::~BrowserHistogramReportingCoordinator() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

}  // namespace enterprise_reporting
