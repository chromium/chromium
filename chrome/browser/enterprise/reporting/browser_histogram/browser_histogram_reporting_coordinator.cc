// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/reporting/browser_histogram/browser_histogram_reporting_coordinator.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/reporting/realtime_event_upload_helper.h"
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"
#include "components/enterprise/browser/reporting/browser_histogram/enterprise_reported_histograms_allowlist.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/enterprise/connectors/core/realtime_reporting_client_base.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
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
      controller_(base::BindRepeating(
                      &BrowserHistogramReportingCoordinator::UploadEvent,
                      base::Unretained(this)),
                  allowlist) {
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

std::optional<RealtimeEventUploadHelper::ReportingContext>
BrowserHistogramReportingCoordinator::ResolveUploadTarget() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
#if !BUILDFLAG(IS_CHROMEOS)
  if (IsBrowserReportingEnabled()) {
    RealtimeEventUploadHelper helper("browser", "browser histogram", nullptr);
    if (std::optional<RealtimeEventUploadHelper::ReportingContext> context =
            helper.PrepareUpload(/*per_profile=*/false)) {
      return context;
    }
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
  return std::nullopt;
}

void BrowserHistogramReportingCoordinator::UploadEvent(
    ::chrome::cros::reporting::proto::Event event,
    BrowserHistogramEventController::UploadDoneCallback done_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<RealtimeEventUploadHelper::ReportingContext> context =
      ResolveUploadTarget();
  if (!context.has_value()) {
    std::move(done_callback)
        .Run(policy::CloudPolicyClient::Result(
            policy::DM_STATUS_TEMPORARY_UNAVAILABLE));
    return;
  }

  context->client->ReportBrowserHistogramEvent(
      std::move(event), context->per_profile, context->dm_token,
      std::move(done_callback));
}

}  // namespace enterprise_reporting
