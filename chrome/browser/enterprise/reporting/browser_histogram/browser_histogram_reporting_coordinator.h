// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_REPORTING_COORDINATOR_H_
#define CHROME_BROWSER_ENTERPRISE_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_REPORTING_COORDINATOR_H_

#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/reporting/realtime_event_upload_helper.h"
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"
#include "components/prefs/pref_change_registrar.h"

class PrefService;
class ProfileManager;

namespace chrome::cros::reporting::proto {
class Event;
}  // namespace chrome::cros::reporting::proto

namespace enterprise_reporting {

// `//chrome/browser` coordinator that owns `BrowserHistogramEventController`,
// toggles it based on browser-level cloud reporting policy, and routes outbound
// `BrowserHistogramEvent` uploads through `RealtimeEventUploadHelper`.
// `local_state` is observed beyond the constructor and can be nullptr.
// `profile_manager` is not currently used and can be nullptr.
// TODO(crbug.com/565114982): Support CloudProfileReportingEnabled via a
// per-profile keyed service once enterprise metrics plumb profile context.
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

  BrowserHistogramEventController& controller_for_testing() {
    return controller_;
  }

 private:
  bool IsBrowserReportingEnabled() const;
  void UpdateActiveState();

  std::optional<RealtimeEventUploadHelper::ReportingContext>
  ResolveUploadTarget();
  void UploadEvent(
      ::chrome::cros::reporting::proto::Event event,
      BrowserHistogramEventController::UploadDoneCallback done_callback);

  SEQUENCE_CHECKER(sequence_checker_);

#if !BUILDFLAG(IS_CHROMEOS)
  raw_ptr<PrefService> local_state_ = nullptr;
  PrefChangeRegistrar local_state_registrar_;
#endif  // !BUILDFLAG(IS_CHROMEOS)

  BrowserHistogramEventController controller_;
};

}  // namespace enterprise_reporting

#endif  // CHROME_BROWSER_ENTERPRISE_REPORTING_BROWSER_HISTOGRAM_BROWSER_HISTOGRAM_REPORTING_COORDINATOR_H_
