// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/reporting/browser_histogram/browser_histogram_reporting_coordinator.h"

#include <string_view>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/sequence_checker.h"
#include "build/build_config.h"
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"
#include "components/enterprise/browser/reporting/browser_histogram/enterprise_reported_histograms_allowlist.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"

namespace enterprise_reporting {

BrowserHistogramReportingCoordinator::BrowserHistogramReportingCoordinator(
    PrefService* local_state,
    ProfileManager* profile_manager)
    : BrowserHistogramReportingCoordinator(local_state,
                                           profile_manager,
                                           kEnterpriseReportedHistograms) {}

BrowserHistogramReportingCoordinator::BrowserHistogramReportingCoordinator(
    PrefService* local_state,
    ProfileManager* /*profile_manager*/,
    base::span<const std::string_view> allowlist)
    :
#if !BUILDFLAG(IS_CHROMEOS)
      local_state_(local_state),
#endif  // !BUILDFLAG(IS_CHROMEOS)
      controller_(allowlist) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Only browser-level CloudReportingEnabled activates the browser-wide
  // controller. Enabling it for CloudProfileReportingEnabled would capture
  // process-wide UMA samples from other (potentially unmanaged) profiles.
  // TODO(crbug.com/565114982): Support CloudProfileReportingEnabled via a
  // per-profile keyed service once enterprise metrics plumb profile context.
#if !BUILDFLAG(IS_CHROMEOS)
  if (local_state_ && local_state_->FindPreference(kCloudReportingEnabled)) {
    local_state_registrar_.Init(local_state_);
    local_state_registrar_.Add(
        kCloudReportingEnabled,
        base::BindRepeating(
            &BrowserHistogramReportingCoordinator::UpdateActiveState,
            base::Unretained(this)));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  UpdateActiveState();
}

BrowserHistogramReportingCoordinator::~BrowserHistogramReportingCoordinator() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool BrowserHistogramReportingCoordinator::IsBrowserReportingEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if BUILDFLAG(IS_CHROMEOS)
  // Browser-level uploads are not supported on ChromeOS (which uses
  // per-profile DM tokens).
  return false;
#else
  return local_state_ && local_state_->FindPreference(kCloudReportingEnabled) &&
         local_state_->GetBoolean(kCloudReportingEnabled);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void BrowserHistogramReportingCoordinator::UpdateActiveState() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  controller_.SetActive(IsBrowserReportingEnabled());
}

}  // namespace enterprise_reporting
