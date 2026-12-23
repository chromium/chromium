// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_SCHEDULER_H_
#define COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_SCHEDULER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "base/values.h"
#include "components/enterprise/browser/reporting/report_uploader.h"
#include "components/enterprise/browser/reporting/report_util.h"
#include "components/enterprise/browser/reporting/user_security_signals_service.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/prefs/pref_change_registrar.h"

namespace policy {
class CloudPolicyClient;
class DMToken;
}  // namespace policy

namespace enterprise_reporting {

class ChromeProfileRequestGenerator;
class RealTimeReportController;
class ReportGenerator;

// Schedules report generation and upload every 24 hours (and upon browser
// update for desktop Chrome) while cloud reporting is enabled via
// administrative policy. If either of these triggers fires while a report is
// being generated, processing is deferred until the existing processing
// completes.
class ReportScheduler : public ReportUploader::Listener {
 public:
  using ReportTriggerCallback = base::RepeatingCallback<void(ReportTrigger)>;

  class Delegate {
   public:
    Delegate();
    Delegate(const Delegate&) = delete;
    Delegate& operator=(const Delegate&) = delete;

    virtual ~Delegate();

    void SetReportTriggerCallback(ReportTriggerCallback callback);

    virtual PrefService* GetPrefService() = 0;

    // Run once after initialization of the scheduler is complete.
    virtual void OnInitializationCompleted();

    // Browser version
    virtual void StartWatchingUpdatesIfNeeded(
        base::Time last_upload,
        base::TimeDelta upload_interval) = 0;
    virtual void StopWatchingUpdates() = 0;
    virtual void OnBrowserVersionUploaded() = 0;

    virtual policy::DMToken GetProfileDMToken() = 0;
    virtual std::string GetProfileClientId() = 0;

    // Security signals
    bool AreSecurityReportsEnabled();
    bool UseCookiesInUploads();
    // Invoked when security signals was uploaded by a report.
    void OnSecuritySignalsUploaded();
    // Returns a monotonically increasing count of Gaia sign-in cookie
    // insertions observed by the user security signals service, or 0 if none.
    uint64_t GetCookieChangeGeneration() const;

    // Returns true if the current profile is an isolated profile.
    virtual bool IsIsolatedProfile() const = 0;

   protected:
    ReportTriggerCallback trigger_report_callback_;
    // Only set for Profile-level schedulers.
    std::unique_ptr<UserSecuritySignalsService> user_security_signals_service_;
  };

  struct CreateParams {
    CreateParams();
    CreateParams(const CreateParams&) = delete;
    CreateParams& operator=(const CreateParams&) = delete;
    CreateParams(CreateParams&& other);
    CreateParams& operator=(CreateParams&& other);
    ~CreateParams();

    raw_ptr<policy::CloudPolicyClient> client;
    std::unique_ptr<ReportGenerator> report_generator;
    std::unique_ptr<RealTimeReportController> real_time_report_controller;
    std::unique_ptr<ChromeProfileRequestGenerator> profile_request_generator;
    std::unique_ptr<ReportScheduler::Delegate> delegate;
    bool require_policy_fetch_with_profile_id = false;
  };

  explicit ReportScheduler(CreateParams params);

  ReportScheduler(const ReportScheduler&) = delete;
  ReportScheduler& operator=(const ReportScheduler&) = delete;

  ~ReportScheduler() override;

  // Returns true if cloud reporting is enabled.
  bool IsReportingEnabled() const;
  // Returns true if security signals reporting is enabled.
  bool AreSecurityReportsEnabled() const;

  // Returns the security signals in the last report successfully uploaded by
  // this scheduler, or std::nullopt if there is none. Unlike a preview
  // generated on demand, it includes signals that are only collected during
  // uploads (e.g. client certificates). Debugging use only (e.g.
  // chrome://connectors-internals).
  const std::optional<base::DictValue>& GetLastUploadedSignals() const;

  // Returns true if next report has been scheduled. The report will be
  // scheduled only if the previous report is uploaded successfully and the
  // reporting policy is still enabled.
  bool IsNextReportScheduledForTesting() const;

  ReportTrigger GetActiveTriggerForTesting() const;
  ReportGenerationConfig GetActiveGenerationConfigForTesting() const;

  void QueueReportUploaderForTesting(std::unique_ptr<ReportUploader> uploader);
  Delegate* GetDelegateForTesting();

  void OnDMTokenUpdated();

  void UploadReport(base::OnceClosure on_report_uploaded);

 private:
  // Observes CloudReportingEnabled policy.
  void RegisterPrefObservers();

  // Handles policy value changes for both kCloudReportingEnabled and
  // kUserSecuritySignalsReporting, including the first policy value check
  // during startup.
  void OnReportEnabledPrefChanged();

  // Returns the security signals mode for the given report type and trigger.
  SecuritySignalsMode GetSecurityMode(ReportType report_type,
                                      ReportTrigger trigger) const;

  // Stops the periodic timer and the update observer, and abandons the report
  // in progress, if any.
  void Stop();

  // Stops status reporting while security signals reporting goes on: stops
  // the periodic timer and the update observer, and drops the status reports,
  // but lets signals-only reports continue.
  void StopStatusReports();

  // Stops the periodic timer and the update observer.
  void StopPeriodicReports();

  // Abandons the report being generated or uploaded, if any.
  void AbandonActiveReport();

  // Clears the per-report snapshots of inputs tracked to decide whether a
  // queued `kTriggerSecurity` should be kept after upload.
  void ResetActiveSignalsSnapshots();

  // Initializes `report_uploader_` if none is currently active, popping a
  // queued test uploader first when present.
  void EnsureReportUploader();

  // Stop the timer if there is any and reschedule the next report based on
  // latest report frequency.
  void RestartReportTimer();

  // Register |cloud_policy_client_| with dm token and client id for desktop
  // browser only. (Chrome OS doesn't need this step here.)
  bool SetupBrowserPolicyClientRegistration();

  // Starts the periodic timer based on the last time a report was uploaded.
  void Start(base::Time last_upload_time);

  // Starts report generation in response to |trigger|.
  void GenerateAndUploadReport(ReportTrigger trigger);

  // Starts report generation workflow.
  void StartReportGeneration(ReportTrigger trigger, bool is_retrying);

  // Returns true if we need to fetch a challenge before generating the report.
  bool NeedChallenge(ReportTrigger trigger,
                     SecuritySignalsMode signals_mode) const;

  // Callback for GenerateChromeProfileChallenge.
  void OnChallengeGenerated(
      ReportTrigger trigger,
      SecuritySignalsMode signals_mode,
      policy::DeviceManagementStatus status,
      const enterprise_management::GenerateChromeProfileChallengeResponse&
          response);

  // Continues report generation after challenge fetch (or if no challenge is
  // needed).
  void ContinueGenerateAndUploadReport(
      ReportTrigger trigger,
      SecuritySignalsMode signals_mode,
      const std::optional<std::string>& challenge);

  // ReportUploader::Listener implementation:
  void OnReportWillRetry(const ReportGenerationConfig& config) override;

  // Continues processing a report (contained in the |result| collection) by
  // sending it to the uploader.
  void OnReportGenerated(
      base::expected<ReportRequestQueue, ReportGenerationError> result);

  // Finishes processing following report upload. |status| indicates the result
  // of the attempted upload.
  void OnReportUploaded(ReportUploader::ReportStatus status);

  // Returns true if an already-queued `kTriggerSecurity` should be preserved
  // after an active signals report finishes with `status`.
  bool ShouldKeepPendingSecurityTrigger(
      ReportUploader::ReportStatus status) const;

  // Initiates report generation for any triggers that arrived during generation
  // of another report.
  void RunPendingTriggers();

  // Records that `active_trigger_` was responsible for an upload attempt.
  void RecordUploadTrigger();

  // Updates kLastUploadTimestamp pref to now and restarts the periodic report
  // timer if cloud reporting is enabled.
  void UpdateLastUploadTimestampAndStartNextReport();

  ReportType TriggerToReportType(ReportTrigger trigger);
  bool IsTriggerEnabled(ReportTrigger trigger) const;

  policy::DMToken GetDMToken();

  std::unique_ptr<Delegate> delegate_;

  // Policy value watcher
  PrefChangeRegistrar pref_change_registrar_;

  raw_ptr<policy::CloudPolicyClient, DanglingUntriaged> cloud_policy_client_;

  base::WallClockTimer request_timer_;

  std::unique_ptr<ReportUploader> report_uploader_;

  std::unique_ptr<ReportGenerator> report_generator_;
  std::unique_ptr<ChromeProfileRequestGenerator> profile_request_generator_;
  std::unique_ptr<RealTimeReportController> real_time_report_controller_;

  // The configuration for  active report generation.
  // If the configuration has `kTriggerNone` as its trigger, it means there is
  // no active report generation/upload in progress.
  ReportGenerationConfig active_report_generation_config_ =
      ReportGenerationConfig(ReportTrigger::kTriggerNone);

  // The start time of the active report generation/upload process.
  base::TimeTicks report_generation_start_time_;

  // True once the active report cycle has sent an upload. Keeps
  // `RecordUploadTrigger()` and `kLastSignalsUploadAttemptTimestamp` to one
  // record per cycle (even when the first upload follows a challenge retry),
  // and tells `ReportUploader::ScheduleRetry()` whether the cycle uploaded.
  bool has_recorded_upload_attempt_ = false;

  // The security signals included in the report that is currently being
  // uploaded, if any. Promoted to `last_uploaded_signals_` once the upload
  // succeeds.
  std::optional<base::DictValue> pending_signals_;

  // The security signals included in the last report that was successfully
  // uploaded, if any. Kept in memory only, as they contain device identifiers.
  std::optional<base::DictValue> last_uploaded_signals_;

  // Snapshots of the inputs that decide whether a queued `kTriggerSecurity`
  // still needs a follow-up report, kept while the active report has
  // `security_signals_mode != SecuritySignalsMode::kNoSignals`. Both are
  // captured when each report attempt starts. The selectors are refreshed when
  // `ContinueGenerateAndUploadReport()` commits to them (a non-empty challenge,
  // or no usable selector left). The cookie-change generation is refreshed
  // right before an upload that uses cookies, because such an upload attaches
  // the profile's cookies when it is sent. Both are reset whenever the active
  // report ends or is abandoned.
  std::optional<base::ListValue> active_cert_selectors_;
  std::optional<uint64_t> active_cookie_change_generation_;

  // The set of triggers that have fired while processing a report (a bitfield
  // of ReportTrigger values). They will be handled following completion of the
  // in-process report.
  uint32_t pending_triggers_ = 0;

  std::string reporting_pref_name_;

  // If true, only schedule reports if the kPoliciesEverFetchedWithProfileId
  // pref is true.
  bool require_policy_fetch_with_profile_id_;

  ReportType status_report_type_;

  std::vector<std::unique_ptr<ReportUploader>> report_uploaders_for_test_;

  base::OnceClosure on_manual_report_uploaded_;

  // Vends the weak pointers bound to the callbacks of the challenge fetch and
  // report generation in progress. They are invalidated when that work is
  // abandoned by `Stop()` or superseded by a new generation, so that a stale
  // result is dropped instead of being taken for the result of a later report.
  base::WeakPtrFactory<ReportScheduler> report_generation_weak_ptr_factory_{
      this};

  base::WeakPtrFactory<ReportScheduler> weak_ptr_factory_{this};
};

}  // namespace enterprise_reporting

#endif  // COMPONENTS_ENTERPRISE_BROWSER_REPORTING_REPORT_SCHEDULER_H_
