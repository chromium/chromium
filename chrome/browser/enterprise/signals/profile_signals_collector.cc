// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/signals/profile_signals_collector.h"

#include <functional>
#include <utility>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/identifiers/profile_id_service_factory.h"
#include "chrome/browser/policy/chrome_policy_blocklist_service_factory.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/device_signals/core/browser/browser_utils.h"
#include "components/device_signals/core/browser/metrics_utils.h"
#include "components/device_signals/core/browser/signals_types.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/device_signals/core/common/platform_utils.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/isolated_mode/isolated_mode_features.h"
#include "components/policy/core/browser/url_list/policy_blocklist_service.h"
#include "components/policy/core/common/cloud/cloud_policy_manager.h"
#include "components/prefs/pref_service.h"
#include "components/version_info/version_info.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/enterprise/signals/app_bound_encryption_state_win.h"
#include "components/device_signals/core/common/signals_features.h"
#endif  // BUILDFLAG(IS_WIN)

namespace device_signals {

namespace {

bool GetBuiltInDnsClientEnabled(PrefService* local_state) {
  CHECK(local_state, base::NotFatalUntil::M161);
  return local_state->GetBoolean(prefs::kBuiltInDnsClientEnabled);
}

#if BUILDFLAG(IS_WIN)
bool ShouldCollectAppBoundEncryptionState(Trigger trigger) {
  switch (trigger) {
    case Trigger::kBrowserNavigation:
      return enterprise_signals::features::
          IsDeviceTrustAppBoundEncryptionStateSignalEnabled();
    case Trigger::kSignalsReport:
      return enterprise_signals::features::
          IsReportAppBoundEncryptionStateEnabled();
    case Trigger::kUnspecified:
    case Trigger::kLoginScreen:
      return false;
  }
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

ProfileSignalsCollector::ProfileSignalsCollector(Profile* profile)
    : BaseSignalsCollector({
          {SignalName::kBrowserContextSignals,
           base::BindRepeating(&ProfileSignalsCollector::GetProfileSignals,
                               base::Unretained(this))},
      }),
      is_isolated_mode_(
          enterprise_isolated_mode::IsCaaEnabledInIsolatedMode() &&
          profile->IsEnterpriseIsolatedModeProfile()),
      policy_blocklist_service_(
          ChromePolicyBlocklistServiceFactory::GetForProfile(profile)),
      profile_prefs_(profile->GetPrefs()),
      policy_manager_(profile->GetCloudPolicyManager()),
      profile_policy_connector_(profile->GetProfilePolicyConnector()),
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
      connectors_service_(
          enterprise_connectors::ConnectorsServiceFactory::GetForBrowserContext(
              profile)),
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
      profile_id_service_(
          enterprise::ProfileIdServiceFactory::GetForProfile(profile)) {

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  CHECK(connectors_service_);
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

  CHECK(policy_blocklist_service_);
  CHECK(profile_policy_connector_);
  CHECK(profile_id_service_);
}

ProfileSignalsCollector::~ProfileSignalsCollector() = default;

void ProfileSignalsCollector::GetProfileSignals(
    UserPermission permission,
    const SignalsAggregationRequest& request,
    SignalsAggregationResponse& response,
    base::OnceClosure done_closure) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  ProfileSignalsResponse& signal_response =
      response.profile_signals_response.emplace();
  signal_response.built_in_dns_client_enabled =
      GetBuiltInDnsClientEnabled(g_browser_process->local_state());
  signal_response.chrome_remote_desktop_app_blocked =
      device_signals::GetChromeRemoteDesktopAppBlocked(
          policy_blocklist_service_);
  signal_response.password_protection_warning_trigger =
      device_signals::GetPasswordProtectionWarningTrigger(profile_prefs_);
  signal_response.profile_enrollment_domain =
      device_signals::TryGetEnrollmentDomain(policy_manager_);
  signal_response.profile_affiliation_ids =
      base::ToVector(profile_policy_connector_->user_affiliation_ids());
  signal_response.safe_browsing_protection_level =
      device_signals::GetSafeBrowsingProtectionLevel(profile_prefs_);
  signal_response.site_isolation_enabled =
      device_signals::GetSiteIsolationEnabled();
  signal_response.profile_id = profile_id_service_->GetProfileId();
  signal_response.is_isolated_mode = is_isolated_mode_;

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
  signal_response.realtime_url_check_mode =
      connectors_service_->GetAppliedRealTimeUrlCheck();
  signal_response.security_event_providers =
      connectors_service_->GetReportingServiceProviderNames();
  signal_response.file_downloaded_providers =
      connectors_service_->GetAnalysisServiceProviderNames(
          enterprise_connectors::FILE_DOWNLOADED);
  signal_response.bulk_data_entry_providers =
      connectors_service_->GetAnalysisServiceProviderNames(
          enterprise_connectors::BULK_DATA_ENTRY);

#if !BUILDFLAG(IS_ANDROID)
  signal_response.file_attached_providers =
      connectors_service_->GetAnalysisServiceProviderNames(
          enterprise_connectors::FILE_ATTACHED);
  // TODO(crbug.com/594804872): Collect print_providers on Android once
  // OnPrintEnterpriseConnector is supported.
  signal_response.print_providers =
      connectors_service_->GetAnalysisServiceProviderNames(
          enterprise_connectors::PRINT);
#endif  // !BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
  if (ShouldCollectAppBoundEncryptionState(request.trigger)) {
    GetAppBoundEncryptionState(
        g_browser_process->os_crypt_async(), g_browser_process->local_state(),
        base::BindOnce(
            &ProfileSignalsCollector::OnAppBoundEncryptionStateCollected,
            weak_factory_.GetWeakPtr(), start_time, std::ref(response),
            std::move(done_closure)));
    return;
  }
#endif  // BUILDFLAG(IS_WIN)

  // Profile signals collection has no failure path once the permission check
  // has passed, so the outcome is always recorded as a success when finished.
  LogSignalCollectionSucceeded(SignalName::kBrowserContextSignals, start_time,
                               /*signal_collection_size=*/std::nullopt);
  std::move(done_closure).Run();
}

#if BUILDFLAG(IS_WIN)
void ProfileSignalsCollector::OnAppBoundEncryptionStateCollected(
    base::TimeTicks start_time,
    SignalsAggregationResponse& response,
    base::OnceClosure done_closure,
    AppBoundEncryptionState state) {
  response.profile_signals_response->app_bound_encryption_state = state;
  LogSignalCollectionSucceeded(SignalName::kBrowserContextSignals, start_time,
                               /*signal_collection_size=*/std::nullopt);
  std::move(done_closure).Run();
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace device_signals
