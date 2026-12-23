// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/report_scheduler.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/metrics/histogram_functions.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/syslog_logging.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/device_signals/core/common/signals_features.h"
#include "components/enterprise/browser/controller/browser_dm_token_storage.h"
#include "components/enterprise/browser/reporting/chrome_profile_request_generator.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/browser/reporting/real_time_report_controller.h"
#include "components/enterprise/browser/reporting/report_generation_config.h"
#include "components/enterprise/browser/reporting/report_generator.h"
#include "components/enterprise/browser/reporting/report_util.h"
#include "components/enterprise/browser/reporting/reporting_delegate_factory.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_service.h"

namespace em = enterprise_management;

namespace enterprise_reporting {

namespace {

const int kMaximumRetry = 6;  // Retry 6 times takes about 4 hours.

bool IsBrowserVersionUploaded(ReportTrigger trigger) {
  switch (trigger) {
    case ReportTrigger::kTriggerTimer:
    case ReportTrigger::kTriggerManual:
    case ReportTrigger::kTriggerUpdate:
    case ReportTrigger::kTriggerNewVersion:
    case ReportTrigger::kTriggerSecurity:
    case ReportTrigger::kTriggerProfileOpened:
      return true;
    case ReportTrigger::kTriggerNone:
      return false;
  }
}

const base::ListValue* FindClientCertificatesSelectors(
    const PrefService* prefs) {
  if (!prefs) {
    return nullptr;
  }
  const PrefService::Preference* pref =
      prefs->FindPreference(kSecuritySignalsClientCertificatesSelectors);
  return pref ? &pref->GetValue()->GetList() : nullptr;
}

base::ListValue GetClientCertificatesSelectors(const PrefService* prefs) {
  const base::ListValue* selectors = FindClientCertificatesSelectors(prefs);
  return selectors ? selectors->Clone() : base::ListValue();
}

bool IsTransientChallengeError(policy::DeviceManagementStatus status) {
  switch (status) {
    case policy::DM_STATUS_REQUEST_FAILED:
    case policy::DM_STATUS_TEMPORARY_UNAVAILABLE:
    case policy::DM_STATUS_SERVICE_TOO_MANY_REQUESTS:
      return true;
    default:
      return false;
  }
}

}  // namespace

ReportScheduler::Delegate::Delegate() = default;
ReportScheduler::Delegate::~Delegate() = default;

void ReportScheduler::Delegate::OnInitializationCompleted() {
  if (user_security_signals_service_) {
    user_security_signals_service_->Start();
  }
}

bool ReportScheduler::Delegate::AreSecurityReportsEnabled() {
  return user_security_signals_service_ &&
         user_security_signals_service_->IsSecuritySignalsReportingEnabled();
}

bool ReportScheduler::Delegate::UseCookiesInUploads() {
  return user_security_signals_service_ &&
         user_security_signals_service_->ShouldUseCookies();
}

void ReportScheduler::Delegate::OnSecuritySignalsUploaded() {
  if (user_security_signals_service_) {
    user_security_signals_service_->OnReportUploaded();
  }
}

uint64_t ReportScheduler::Delegate::GetCookieChangeGeneration() const {
  return user_security_signals_service_
             ? user_security_signals_service_->cookie_change_generation()
             : 0;
}

ReportScheduler::CreateParams::CreateParams() = default;
ReportScheduler::CreateParams::CreateParams(
    ReportScheduler::CreateParams&& other) = default;
ReportScheduler::CreateParams& ReportScheduler::CreateParams::operator=(
    ReportScheduler::CreateParams&& other) = default;
ReportScheduler::CreateParams::~CreateParams() = default;

void ReportScheduler::Delegate::SetReportTriggerCallback(
    ReportScheduler::ReportTriggerCallback callback) {
  DCHECK(trigger_report_callback_.is_null());
  trigger_report_callback_ = std::move(callback);
}

ReportScheduler::ReportScheduler(CreateParams params)
    : delegate_(std::move(params.delegate)),
      cloud_policy_client_(params.client),
      report_generator_(std::move(params.report_generator)),
      profile_request_generator_(std::move(params.profile_request_generator)),
      real_time_report_controller_(
          std::move(params.real_time_report_controller)) {
  DCHECK(cloud_policy_client_);
  DCHECK(delegate_);

  if (report_generator_) {
    reporting_pref_name_ = std::string(kCloudReportingEnabled);
    status_report_type_ = ReportType::kBrowser;
  } else {
    reporting_pref_name_ = std::string(kCloudProfileReportingEnabled);
    status_report_type_ = ReportType::kProfileReport;
  }

  require_policy_fetch_with_profile_id_ =
      params.require_policy_fetch_with_profile_id;
  PrefService* prefs = delegate_->GetPrefService();
  if (require_policy_fetch_with_profile_id_ &&
      prefs->GetBoolean(reporting_pref_name_)) {
    // Pref should be registered in this PrefService.
    CHECK(delegate_->GetPrefService()->FindPreference(
        kPoliciesEverFetchedWithProfileId));
    base::UmaHistogramBoolean(
        "Enterprise.PoliciesEverFetchedWithProfileId",
        prefs->GetBoolean(kPoliciesEverFetchedWithProfileId));
  }

  delegate_->SetReportTriggerCallback(
      base::BindRepeating(&ReportScheduler::GenerateAndUploadReport,
                          weak_ptr_factory_.GetWeakPtr()));

  RegisterPrefObservers();

  delegate_->OnInitializationCompleted();

  if (base::FeatureList::IsEnabled(kUploadReportOnProfileOpen) &&
      profile_request_generator_) {
    if (IsReportingEnabled() || AreSecurityReportsEnabled()) {
      // Post this task to avoid running the callback synchronously during the
      // construction of `ReportScheduler`.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&ReportScheduler::GenerateAndUploadReport,
                                    weak_ptr_factory_.GetWeakPtr(),
                                    ReportTrigger::kTriggerProfileOpened));
    }
  }
}

ReportScheduler::~ReportScheduler() {
  if (report_uploader_) {
    report_uploader_->RemoveListener(this);
  }
}

bool ReportScheduler::IsReportingEnabled() const {
  if (delegate_->IsIsolatedProfile()) {
    return false;
  }
  PrefService* prefs = delegate_->GetPrefService();
  if (require_policy_fetch_with_profile_id_) {
    return prefs->GetBoolean(reporting_pref_name_) &&
           prefs->GetBoolean(kPoliciesEverFetchedWithProfileId);
  }
  return prefs->GetBoolean(reporting_pref_name_);
}

bool ReportScheduler::AreSecurityReportsEnabled() const {
  return delegate_->AreSecurityReportsEnabled();
}

const std::optional<base::DictValue>& ReportScheduler::GetLastUploadedSignals()
    const {
  return last_uploaded_signals_;
}

bool ReportScheduler::IsNextReportScheduledForTesting() const {
  return request_timer_.IsRunning();
}

ReportTrigger ReportScheduler::GetActiveTriggerForTesting() const {
  return active_report_generation_config_.report_trigger;
}

ReportGenerationConfig ReportScheduler::GetActiveGenerationConfigForTesting()
    const {
  return active_report_generation_config_;
}

void ReportScheduler::QueueReportUploaderForTesting(
    std::unique_ptr<ReportUploader> uploader) {
  report_uploaders_for_test_.push_back(std::move(uploader));
}

ReportScheduler::Delegate* ReportScheduler::GetDelegateForTesting() {
  return delegate_.get();
}

void ReportScheduler::OnDMTokenUpdated() {
  OnReportEnabledPrefChanged();
  if (real_time_report_controller_) {
    real_time_report_controller_->OnDMTokenUpdated(GetDMToken());
  }
}

void ReportScheduler::UploadReport(base::OnceClosure on_report_uploaded) {
  ReportTrigger trigger = kTriggerNone;
  if (IsReportingEnabled()) {
    trigger = kTriggerManual;
  } else if (delegate_->AreSecurityReportsEnabled()) {
    trigger = kTriggerSecurity;
  } else {
    VLOG(1) << "Reporting is not enabled.";
    std::move(on_report_uploaded).Run();
    return;
  }

  if (on_manual_report_uploaded_) {
    VLOG(1) << "Another report is uploading.";
    std::move(on_report_uploaded).Run();
    return;
  }
  on_manual_report_uploaded_ = std::move(on_report_uploaded);
  GenerateAndUploadReport(trigger);
}

void ReportScheduler::RegisterPrefObservers() {
  auto callback = base::BindRepeating(
      &ReportScheduler::OnReportEnabledPrefChanged, base::Unretained(this));

  PrefService* prefs = delegate_->GetPrefService();
  pref_change_registrar_.Init(prefs);
  pref_change_registrar_.Add(reporting_pref_name_, callback);
  if (require_policy_fetch_with_profile_id_ &&
      !prefs->GetBoolean(kPoliciesEverFetchedWithProfileId)) {
    pref_change_registrar_.Add(kPoliciesEverFetchedWithProfileId, callback);
  }

  // Trigger first pref check during launch process.
  OnDMTokenUpdated();
}

void ReportScheduler::OnReportEnabledPrefChanged() {
  if (!IsReportingEnabled()) {
    // Signals-only reports don't need status reporting, so let them go on
    // while security signals reporting is enabled.
    if (AreSecurityReportsEnabled()) {
      StopStatusReports();
    } else {
      Stop();
    }
    return;
  }

  // For Chrome OS, it needn't register the cloud policy client here. The
  // |dm_token| and |client_id| should have already existed after the client is
  // initialized, and will keep valid during whole life-cycle.
  if (!SetupBrowserPolicyClientRegistration()) {
    Stop();
    return;
  }

  // Start the periodic report timer.
  RestartReportTimer();
  if (!pref_change_registrar_.IsObserved(kCloudReportingUploadFrequency)) {
    pref_change_registrar_.Add(
        kCloudReportingUploadFrequency,
        base::BindRepeating(&ReportScheduler::RestartReportTimer,
                            base::Unretained(this)));
  }

  // Only device report generator support real time partial version report with
  // DM Server. With longer term, this should use `real_time_report_controller_`
  // instead.
  if (report_generator_) {
    delegate_->StartWatchingUpdatesIfNeeded(
        delegate_->GetPrefService()->GetTime(kLastUploadTimestamp),
        delegate_->GetPrefService()->GetTimeDelta(
            kCloudReportingUploadFrequency));
  }
}

void ReportScheduler::Stop() {
  StopPeriodicReports();
  pending_triggers_ = 0;
  // Signals-only reports may still be uploaded after `Stop()`, e.g. following
  // a persistent upload error. Only clear the signals from the last successful
  // upload when signals reporting is disabled too.
  if (!AreSecurityReportsEnabled()) {
    last_uploaded_signals_.reset();
  }
  AbandonActiveReport();
}

void ReportScheduler::StopStatusReports() {
  StopPeriodicReports();

  // Status triggers are disabled from now on. Drop the queued ones, since
  // `RunPendingTriggers()` would favor them over the queued signals triggers,
  // and then drop those.
  pending_triggers_ &=
      ~(ReportTrigger::kTriggerTimer | ReportTrigger::kTriggerManual |
        ReportTrigger::kTriggerUpdate | ReportTrigger::kTriggerNewVersion);

  // A signals-only report in progress goes on. A report with status data must
  // not be uploaded anymore.
  if (active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerNone ||
      active_report_generation_config_.security_signals_mode ==
          SecuritySignalsMode::kSignalsOnly) {
    return;
  }
  // Replace the signals of the abandoned report with a signals-only report.
  if (active_report_generation_config_.security_signals_mode !=
      SecuritySignalsMode::kNoSignals) {
    pending_triggers_ |= ReportTrigger::kTriggerSecurity;
  }
  AbandonActiveReport();
  // Running the manual upload callback may have started a report already.
  if (active_report_generation_config_.report_trigger ==
      ReportTrigger::kTriggerNone) {
    RunPendingTriggers();
  }
}

void ReportScheduler::StopPeriodicReports() {
  request_timer_.Stop();
  if (report_generator_) {
    delegate_->StopWatchingUpdates();
  }
  if (pref_change_registrar_.IsObserved(kCloudReportingUploadFrequency)) {
    pref_change_registrar_.Remove(kCloudReportingUploadFrequency);
  }
}

void ReportScheduler::AbandonActiveReport() {
  if (report_uploader_) {
    report_uploader_->RemoveListener(this);
  }
  report_uploader_.reset();
  // Drop the result of the challenge fetch or report generation in progress,
  // if any, so that it is not taken for the result of the next report.
  report_generation_weak_ptr_factory_.InvalidateWeakPtrs();
  active_report_generation_config_ =
      ReportGenerationConfig(ReportTrigger::kTriggerNone);
  pending_signals_.reset();
  has_recorded_upload_attempt_ = false;
  ResetActiveSignalsSnapshots();
  if (on_manual_report_uploaded_) {
    std::move(on_manual_report_uploaded_).Run();
  }
}

void ReportScheduler::ResetActiveSignalsSnapshots() {
  active_cert_selectors_.reset();
  active_cookie_change_generation_.reset();
}

void ReportScheduler::EnsureReportUploader() {
  if (!report_uploader_ && !report_uploaders_for_test_.empty()) {
    report_uploader_ = std::move(report_uploaders_for_test_.front());
    report_uploaders_for_test_.erase(report_uploaders_for_test_.begin());
  } else if (!report_uploader_) {
    report_uploader_ =
        std::make_unique<ReportUploader>(cloud_policy_client_, kMaximumRetry);
  }
}

void ReportScheduler::RestartReportTimer() {
  request_timer_.Stop();
  Start(delegate_->GetPrefService()->GetTime(kLastUploadTimestamp));
}

bool ReportScheduler::SetupBrowserPolicyClientRegistration() {
  if (cloud_policy_client_->is_registered()) {
    return true;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (!profile_request_generator_) {
    // Browser reporting uses the device-level CloudPolicyClient which is
    // initialized and registered outside of this class on ChromeOS.
    return true;
  }
#endif

  auto dm_token = GetDMToken();
  std::string client_id;
  if (profile_request_generator_) {
    // Get token for profile reporting
    client_id = delegate_->GetProfileClientId();
  } else {
    // Get token for browser reporting
#if !BUILDFLAG(IS_CHROMEOS)
    client_id = policy::BrowserDMTokenStorage::Get()->RetrieveClientId();
#else
    NOTREACHED();
#endif
  }
  if (!dm_token.is_valid() || client_id.empty()) {
    VLOG(1)
        << "Enterprise reporting is disabled because device or profile is not "
           "enrolled.";
    return false;
  }

  cloud_policy_client_->SetupRegistration(
      dm_token.value(), client_id,
      /*user_affiliation_ids=*/std::vector<std::string>());
  return true;
}

void ReportScheduler::Start(base::Time last_upload_time) {
  // The next report is triggered 24h after the previous was uploaded.
  const base::Time next_upload_time =
      last_upload_time +
      delegate_->GetPrefService()->GetTimeDelta(kCloudReportingUploadFrequency);
  if (VLOG_IS_ON(1)) {
    base::TimeDelta first_request_delay = next_upload_time - base::Time::Now();
    VLOG(1) << "Schedule the first report in about "
            << first_request_delay.InHours() << " hour(s) and "
            << first_request_delay.InMinutes() % 60 << " minute(s).";
  }
  request_timer_.Start(FROM_HERE, next_upload_time,
                       base::BindOnce(&ReportScheduler::GenerateAndUploadReport,
                                      base::Unretained(this), kTriggerTimer));
}

SecuritySignalsMode ReportScheduler::GetSecurityMode(
    ReportType report_type,
    ReportTrigger trigger) const {
  if (!delegate_->AreSecurityReportsEnabled() ||
      report_type != ReportType::kProfileReport) {
    return SecuritySignalsMode::kNoSignals;
  }

  if (trigger == ReportTrigger::kTriggerSecurity) {
    return SecuritySignalsMode::kSignalsOnly;
  }

  if (trigger == ReportTrigger::kTriggerProfileOpened) {
    return IsReportingEnabled() ? SecuritySignalsMode::kSignalsAttached
                                : SecuritySignalsMode::kSignalsOnly;
  }

  return SecuritySignalsMode::kSignalsAttached;
}

bool ReportScheduler::IsTriggerEnabled(ReportTrigger trigger) const {
  switch (trigger) {
    case ReportTrigger::kTriggerSecurity:
      return AreSecurityReportsEnabled();
    case ReportTrigger::kTriggerProfileOpened:
      return !delegate_->IsIsolatedProfile() &&
             (IsReportingEnabled() || AreSecurityReportsEnabled());
    case ReportTrigger::kTriggerTimer:
    case ReportTrigger::kTriggerManual:
    case ReportTrigger::kTriggerUpdate:
    case ReportTrigger::kTriggerNewVersion:
      return IsReportingEnabled();
    case ReportTrigger::kTriggerNone:
      return false;
  }
}

void ReportScheduler::GenerateAndUploadReport(ReportTrigger trigger) {
  if (!IsTriggerEnabled(trigger)) {
    VLOG_POLICY(1, REPORTING)
        << "Discarding report trigger: " << ReportTriggerToString(trigger)
        << " (reporting is disabled)";
    return;
  }

  if (delegate_->AreSecurityReportsEnabled()) {
    // Does nothing if client is already registered.
    if (!SetupBrowserPolicyClientRegistration()) {
      return;
    }
  }

  if (active_report_generation_config_.report_trigger != kTriggerNone) {
    // A report is already being generated. Remember this trigger to be handled
    // once the current report completes.
    if (trigger == ReportTrigger::kTriggerTimer &&
        active_report_generation_config_.report_trigger ==
            ReportTrigger::kTriggerTimer) {
      // If a new timer trigger fires while a previous timer-triggered report
      // is still active, it indicates that the previous report generation
      // or upload has overrun the cycle (e.g. due to retries or slow
      // generation).
      base::UmaHistogramBoolean("Enterprise.CloudReporting.SchedulerOverrun",
                                true);
    }
    pending_triggers_ |= trigger;
    return;
  }

  if (trigger == ReportTrigger::kTriggerTimer) {
    base::UmaHistogramBoolean("Enterprise.CloudReporting.SchedulerOverrun",
                              false);
  }

  StartReportGeneration(trigger, /*is_retrying=*/false);
}

void ReportScheduler::StartReportGeneration(ReportTrigger trigger,
                                            bool is_retrying) {
  // Only the challenge fetch and report generation started below may deliver
  // a result.
  report_generation_weak_ptr_factory_.InvalidateWeakPtrs();
  report_generation_start_time_ = base::TimeTicks::Now();

  ReportType report_type = TriggerToReportType(trigger);
  SecuritySignalsMode signals_mode = GetSecurityMode(report_type, trigger);

  // Set active config trigger so we know we are generating. The signals mode
  // tells whether the report includes status data until it's generated.
  active_report_generation_config_.report_trigger = trigger;
  active_report_generation_config_.security_signals_mode = signals_mode;
  active_report_generation_config_.is_retrying = is_retrying;

  if (signals_mode != SecuritySignalsMode::kNoSignals) {
    active_cert_selectors_ =
        GetClientCertificatesSelectors(delegate_->GetPrefService());
    active_cookie_change_generation_ = delegate_->GetCookieChangeGeneration();
  } else {
    ResetActiveSignalsSnapshots();
  }

  if (NeedChallenge(trigger, signals_mode)) {
    cloud_policy_client_->GenerateChromeProfileChallenge(
        base::BindOnce(&ReportScheduler::OnChallengeGenerated,
                       report_generation_weak_ptr_factory_.GetWeakPtr(),
                       trigger, signals_mode));
  } else {
    ContinueGenerateAndUploadReport(trigger, signals_mode, std::nullopt);
  }
}

bool ReportScheduler::NeedChallenge(ReportTrigger trigger,
                                    SecuritySignalsMode signals_mode) const {
  // Certificates are only collected when certificate collection is enabled, so
  // a challenge outage must not hold back reports that never include them.
  if (signals_mode == SecuritySignalsMode::kNoSignals ||
      !enterprise_signals::features::IsCertificateCollectionEnabled()) {
    return false;
  }

  const base::ListValue* selectors =
      FindClientCertificatesSelectors(delegate_->GetPrefService());
  // A challenge is only needed if at least one selector is usable.
  return selectors &&
         std::ranges::any_of(*selectors, &IsUsableCertificateSelector);
}

void ReportScheduler::OnChallengeGenerated(
    ReportTrigger trigger,
    SecuritySignalsMode signals_mode,
    policy::DeviceManagementStatus status,
    const em::GenerateChromeProfileChallengeResponse& response) {
  // If we were stopped while waiting for the challenge, abort.
  if (active_report_generation_config_.report_trigger ==
      ReportTrigger::kTriggerNone) {
    return;
  }

  std::optional<std::string> challenge;
  if (status == policy::DM_STATUS_SUCCESS) {
    VLOG_POLICY(1, REPORTING)
        << "Successfully generated Chrome profile challenge.";
    challenge = response.challenge();
  } else {
    LOG_POLICY(ERROR, REPORTING)
        << "Failed to fetch Chrome profile challenge: " << status;
    // Retry transient failures when usable selectors are still configured so we
    // do not upload a certificate-less report that DMServer cannot distinguish
    // from zero matching certificates (including on a verify-leg 503 retry).
    // Non-transient failures (for example HTTP 400 when certificate attestation
    // is disabled server-side) still proceed without a challenge.
    if (IsTransientChallengeError(status) &&
        NeedChallenge(trigger, signals_mode)) {
      active_report_generation_config_ = ReportGenerationConfig(
          trigger, TriggerToReportType(trigger), signals_mode,
          delegate_->UseCookiesInUploads(), /*challenge=*/std::nullopt,
          /*client_certificates_selectors=*/{},
          active_report_generation_config_.is_retrying);
      EnsureReportUploader();
      CHECK(!report_uploader_->HasListener(this));
      report_uploader_->SetListener(this);
      report_uploader_->ScheduleRetry(
          active_report_generation_config_,
          /*has_attempted_upload=*/has_recorded_upload_attempt_,
          base::BindOnce(&ReportScheduler::OnReportUploaded,
                         base::Unretained(this)));
      return;
    }
  }
  ContinueGenerateAndUploadReport(trigger, signals_mode, challenge);
}

void ReportScheduler::ContinueGenerateAndUploadReport(
    ReportTrigger trigger,
    SecuritySignalsMode signals_mode,
    const std::optional<std::string>& challenge) {
  // If we were stopped while waiting for the challenge, abort.
  if (active_report_generation_config_.report_trigger ==
      ReportTrigger::kTriggerNone) {
    return;
  }

  ReportType report_type = TriggerToReportType(trigger);
  base::ListValue cert_selectors =
      GetClientCertificatesSelectors(delegate_->GetPrefService());
  // The policy may have changed while the challenge was being fetched. If no
  // usable selector is left, no certificate is collected, so the challenge is
  // dropped.
  bool has_usable_selector =
      std::ranges::any_of(cert_selectors, &IsUsableCertificateSelector);
  if (signals_mode != SecuritySignalsMode::kNoSignals &&
      ((challenge.has_value() && !challenge->empty()) ||
       !has_usable_selector)) {
    // Update the snapshot when this report reflects `cert_selectors`:
    // - Non-empty challenge: `profile_request_generator_` evaluates the
    //   refreshed selectors below.
    // - No usable selectors: no certificates are collected regardless of
    //   whether the challenge fetch succeeded.
    // This avoids a redundant follow-up for changes already included here,
    // while still detecting selectors re-added later in the report.
    //
    // Otherwise (`challenge` is absent or empty with usable selectors), keep
    // the `StartReportGeneration()` snapshot so a selector change during a
    // failed fetch is not lost, and a failed or empty fetch alone does not keep
    // the follow-up when selectors are unchanged.
    active_cert_selectors_ = cert_selectors.Clone();
  }
  bool is_retrying = active_report_generation_config_.is_retrying;
  active_report_generation_config_ = ReportGenerationConfig(
      trigger, report_type, signals_mode, delegate_->UseCookiesInUploads(),
      has_usable_selector ? challenge : std::nullopt, std::move(cert_selectors),
      is_retrying);

  VLOG_POLICY(1, REPORTING)
      << "Starting report generation with the following configuration: "
      << active_report_generation_config_.ToString();

  if (report_type == ReportType::kProfileReport) {
    DCHECK(profile_request_generator_);
    profile_request_generator_->Generate(
        active_report_generation_config_,
        base::BindOnce(&ReportScheduler::OnReportGenerated,
                       report_generation_weak_ptr_factory_.GetWeakPtr()));
  } else {
    DCHECK(report_generator_);
    report_generator_->Generate(
        active_report_generation_config_.report_type,
        base::BindOnce(&ReportScheduler::OnReportGenerated,
                       report_generation_weak_ptr_factory_.GetWeakPtr()));
  }
}

void ReportScheduler::OnReportWillRetry(const ReportGenerationConfig& config) {
  CHECK_EQ(config, active_report_generation_config_);
  if (!IsTriggerEnabled(config.report_trigger)) {
    VLOG_POLICY(1, REPORTING) << "Discarding report retry: "
                              << ReportTriggerToString(config.report_trigger)
                              << " (reporting is disabled)";
    OnReportUploaded(ReportUploader::kTransientError);
    return;
  }

  StartReportGeneration(config.report_trigger, /*is_retrying=*/true);
}

void ReportScheduler::OnReportGenerated(
    base::expected<ReportRequestQueue, ReportGenerationError> result) {
  // If we were stopped while generating the report, abort.
  if (active_report_generation_config_.report_trigger ==
      ReportTrigger::kTriggerNone) {
    return;
  }

  if (!result.has_value()) {
    RecordReportGenerationErrorMetric(result.error());
    SYSLOG(ERROR) << base::StringPrintf(
        "Error generating the base reports with error %d. Retrying next cycle.",
        result.error());
    OnReportUploaded(ReportUploader::kTransientError);
    return;
  }

  ReportRequestQueue requests = std::move(result).value();
  if (requests.empty()) {
    SYSLOG(ERROR)
        << "No cloud report can be generated. Likely the report is too large.";
    // Do not restart the periodic report timer, as it's likely that subsequent
    // attempts to generate status reports would also fail.
    if (report_uploader_) {
      report_uploader_->RemoveListener(this);
    }
    ResetActiveSignalsSnapshots();
    has_recorded_upload_attempt_ = false;
    active_report_generation_config_ =
        ReportGenerationConfig(ReportTrigger::kTriggerNone);
    RunPendingTriggers();
    return;
  }
  VLOG_POLICY(1, REPORTING) << "Uploading enterprise report.";
  EnsureReportUploader();

  if (active_report_generation_config_.security_signals_mode !=
      SecuritySignalsMode::kNoSignals) {
    CHECK(!report_uploader_->HasListener(this));
    report_uploader_->SetListener(this);

    // An upload that uses cookies attaches them when it is sent, so sign-in
    // cookie insertions before this point are already covered by it.
    if (active_report_generation_config_.use_cookies) {
      active_cookie_change_generation_ = delegate_->GetCookieChangeGeneration();
    }

    // Signals are only attached to profile reports, which consist of a single
    // request. Keep a copy of what is about to be uploaded so that it can be
    // surfaced for debugging once the upload succeeds.
    if (!requests.empty() && active_report_generation_config_.report_type ==
                                 ReportType::kProfileReport) {
      pending_signals_ = GetSecuritySignalsDictInReport(
          requests.front()->GetChromeProfileReportRequest(),
          /*include_policy_summary=*/true);
    }
  }

  if (!has_recorded_upload_attempt_) {
    has_recorded_upload_attempt_ = true;
    RecordUploadTrigger();
    if (active_report_generation_config_.security_signals_mode !=
        SecuritySignalsMode::kNoSignals) {
      delegate_->GetPrefService()->SetTime(kLastSignalsUploadAttemptTimestamp,
                                           base::Time::Now());
    }
  }

  report_uploader_->SetRequestAndUpload(
      active_report_generation_config_, std::move(requests),
      base::BindOnce(&ReportScheduler::OnReportUploaded,
                     base::Unretained(this)));
}

void ReportScheduler::OnReportUploaded(ReportUploader::ReportStatus status) {
  // If we were stopped while uploading the report, abort.
  if (active_report_generation_config_.report_trigger ==
      ReportTrigger::kTriggerNone) {
    return;
  }
  VLOG_POLICY(1, REPORTING)
      << "The enterprise report upload result " << status << ".";
  if (report_uploader_) {
    report_uploader_->RemoveListener(this);
  }
  switch (status) {
    case ReportUploader::kSuccess:
      // Schedule the next report for success. Reset uploader to reset failure
      // count.
      report_uploader_.reset();
      if (IsBrowserVersionUploaded(
              active_report_generation_config_.report_trigger)) {
        delegate_->OnBrowserVersionUploaded();
      }

      // Signals-only report does not contain most content of a status report
      // and should not update this timestamp.
      if (active_report_generation_config_.report_trigger !=
          ReportTrigger::kTriggerSecurity) {
        delegate_->GetPrefService()->SetTime(kLastUploadSucceededTimestamp,
                                             base::Time::Now());
      }

      if (active_report_generation_config_.security_signals_mode !=
          SecuritySignalsMode::kNoSignals) {
        delegate_->GetPrefService()->SetTime(
            kLastSignalsUploadSucceededTimestamp, base::Time::Now());
        delegate_->GetPrefService()->SetString(
            kLastSignalsUploadSucceededConfig,
            active_report_generation_config_.ToString());
        if (pending_signals_) {
          last_uploaded_signals_ =
              std::exchange(pending_signals_, std::nullopt);
        }
      }

      UpdateLastUploadTimestampAndStartNextReport();
      break;
    case ReportUploader::kTransientError:
      // Stop retrying and schedule the next report to avoid stale report.
      // Failure count is not reset so retry delay remains.
      UpdateLastUploadTimestampAndStartNextReport();
      break;
    case ReportUploader::kPersistentError:
      Stop();
      // No future upload until Chrome relaunch or pref change event.
      break;
  }

  if (active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerManual ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerTimer ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerProfileOpened) {
    // For profile-level reporting, Timer, Manual and ProfileOpened reports
    // are exactly the same. If we just uploaded one, skip the others.
    pending_triggers_ &= ~ReportTrigger::kTriggerTimer;
    pending_triggers_ &= ~ReportTrigger::kTriggerManual;
    pending_triggers_ &= ~ReportTrigger::kTriggerProfileOpened;
  }

  if (active_report_generation_config_.security_signals_mode !=
      SecuritySignalsMode::kNoSignals) {
    delegate_->OnSecuritySignalsUploaded();
    // A report with signals includes security signals already, so clear any
    // queued security trigger unless the upload succeeded and a CAA-relevant
    // input (certificate selectors or sign-in cookie generation) changed after
    // this report snapshotted its inputs.
    if (!ShouldKeepPendingSecurityTrigger(status)) {
      pending_triggers_ &= ~ReportTrigger::kTriggerSecurity;
    }
  }

  if (active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerManual ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerTimer ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerSecurity ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerProfileOpened) {
    if (on_manual_report_uploaded_) {
      std::move(on_manual_report_uploaded_).Run();
    }
  }

  std::string_view report_type_suffix =
      GetReportTypeMetricSuffix(active_report_generation_config_.report_type);
  std::string_view signals_suffix = GetSecuritySignalsModeMetricSuffix(
      active_report_generation_config_.security_signals_mode);

  base::UmaHistogramLongTimes(
      base::StrCat({"Enterprise.CloudReporting.ReportUploadLatency.",
                    report_type_suffix, signals_suffix}),
      base::TimeTicks::Now() - report_generation_start_time_);

  pending_signals_.reset();
  has_recorded_upload_attempt_ = false;
  ResetActiveSignalsSnapshots();
  active_report_generation_config_ =
      ReportGenerationConfig(ReportTrigger::kTriggerNone);

  RunPendingTriggers();
}

bool ReportScheduler::ShouldKeepPendingSecurityTrigger(
    ReportUploader::ReportStatus status) const {
  // On transient errors (exhausted `ReportUploader` retries, report generation
  // failures, or retries aborted when a trigger is disabled), defer to the
  // periodic timer instead of immediately re-uploading. Persistent errors never
  // reach this point, because `Stop()` resets the active report and clears
  // `pending_triggers_` first.
  if (status != ReportUploader::kSuccess) {
    return false;
  }
  // Never synthesize `kTriggerSecurity` when it was not already queued, so
  // upstream gating (such as isolated-mode `can_upload_signals_` and
  // `kPolicyDataCollectionEnabled`) is not bypassed.
  if ((pending_triggers_ & ReportTrigger::kTriggerSecurity) == 0) {
    return false;
  }
  // Without certificate collection, a selector change cannot change a report.
  if (active_cert_selectors_ &&
      enterprise_signals::features::IsCertificateCollectionEnabled()) {
    const base::ListValue* selectors =
        FindClientCertificatesSelectors(delegate_->GetPrefService());
    if (selectors ? *selectors != *active_cert_selectors_
                  : !active_cert_selectors_->empty()) {
      return true;
    }
  }
  return active_cookie_change_generation_ &&
         delegate_->GetCookieChangeGeneration() !=
             *active_cookie_change_generation_;
}

void ReportScheduler::RunPendingTriggers() {
  DCHECK_EQ(active_report_generation_config_.report_trigger,
            ReportTrigger::kTriggerNone);
  if (!pending_triggers_) {
    return;
  }

  // Timer-triggered reports are a superset of those triggered by an update or a
  // new version, so favor them and consider that they serve all purposes.

  ReportTrigger trigger;
  if ((pending_triggers_ & ReportTrigger::kTriggerTimer) != 0) {
    // Timer-triggered reports contain data of all other report types.
    trigger = ReportTrigger::kTriggerTimer;
    pending_triggers_ = 0;
  } else if ((pending_triggers_ & ReportTrigger::kTriggerManual) != 0) {
    // Manual-triggered reports also contains all data.
    trigger = kTriggerManual;
    pending_triggers_ = 0;
  } else if ((pending_triggers_ & ReportTrigger::kTriggerProfileOpened) != 0) {
    trigger = kTriggerProfileOpened;
    pending_triggers_ = 0;
  } else if ((pending_triggers_ & ReportTrigger::kTriggerSecurity) != 0) {
    trigger = kTriggerSecurity;
    pending_triggers_ &= ~ReportTrigger::kTriggerSecurity;
  } else {
    // Update and NewVersion triggers lead to the same report content being
    // uploaded.
    if ((pending_triggers_ & ReportTrigger::kTriggerUpdate) != 0) {
      trigger = ReportTrigger::kTriggerUpdate;
      pending_triggers_ &= ~ReportTrigger::kTriggerUpdate;
    }

    if ((pending_triggers_ & ReportTrigger::kTriggerNewVersion) != 0) {
      trigger = ReportTrigger::kTriggerNewVersion;
      pending_triggers_ &= ~ReportTrigger::kTriggerNewVersion;
    }
  }

  GenerateAndUploadReport(trigger);
}

void ReportScheduler::RecordUploadTrigger() {
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class Sample {
    kNone = 0,
    kTimer = 1,
    kUpdate = 2,
    kNewVersion = 3,
    kExtensionRequest = 4,          // Deprecated.
    kExtensionRequestRealTime = 5,  // Deprecated.
    kManual = 6,
    kSecurity = 7,
    kProfileOpened = 8,
    kMaxValue = kProfileOpened
  } sample = Sample::kNone;
  switch (active_report_generation_config_.report_trigger) {
    case ReportTrigger::kTriggerNone:
      break;
    case ReportTrigger::kTriggerTimer:
      sample = Sample::kTimer;
      break;
    case ReportTrigger::kTriggerManual:
      sample = Sample::kManual;
      break;
    case ReportTrigger::kTriggerUpdate:
      sample = Sample::kUpdate;
      break;
    case ReportTrigger::kTriggerNewVersion:
      sample = Sample::kNewVersion;
      break;
    case ReportTrigger::kTriggerSecurity:
      sample = Sample::kSecurity;
      break;
    case ReportTrigger::kTriggerProfileOpened:
      sample = Sample::kProfileOpened;
      break;
  }
  base::UmaHistogramEnumeration("Enterprise.CloudReportingUploadTrigger",
                                sample);

  if (active_report_generation_config_.security_signals_mode !=
      SecuritySignalsMode::kNoSignals) {
    base::UmaHistogramEnumeration(
        "Enterprise.SecurityReport.User.Mode",
        active_report_generation_config_.security_signals_mode);
  }
}

void ReportScheduler::UpdateLastUploadTimestampAndStartNextReport() {
  if (active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerTimer ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerManual ||
      active_report_generation_config_.report_trigger ==
          ReportTrigger::kTriggerProfileOpened) {
    const base::Time now = base::Time::Now();
    delegate_->GetPrefService()->SetTime(kLastUploadTimestamp, now);
    if (IsReportingEnabled()) {
      Start(now);
    }
  }
}

ReportType ReportScheduler::TriggerToReportType(ReportTrigger trigger) {
  switch (trigger) {
    case ReportTrigger::kTriggerNone:
      NOTREACHED();
    case ReportTrigger::kTriggerTimer:
    case ReportTrigger::kTriggerManual:
      return status_report_type_;
    case ReportTrigger::kTriggerProfileOpened:
      return ReportType::kProfileReport;
    case ReportTrigger::kTriggerUpdate:
      return ReportType::kBrowserVersion;
    case ReportTrigger::kTriggerNewVersion:
      return ReportType::kBrowserVersion;
    case ReportTrigger::kTriggerSecurity:
      // Security triggers are not supported at the browser-level yet.
      return ReportType::kProfileReport;
  }
}

policy::DMToken ReportScheduler::GetDMToken() {
  if (profile_request_generator_) {
    return delegate_->GetProfileDMToken();
  }
#if BUILDFLAG(IS_CHROMEOS)
  return policy::DMToken::CreateValidToken(cloud_policy_client_->dm_token());
#else
  return policy::BrowserDMTokenStorage::Get()->RetrieveDMToken();
#endif
}

}  // namespace enterprise_reporting
