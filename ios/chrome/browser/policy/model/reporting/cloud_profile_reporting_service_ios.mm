// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/reporting/cloud_profile_reporting_service_ios.h"

#import <memory>
#import <string>
#import <utility>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/task_traits.h"
#import "components/enterprise/browser/identifiers/profile_id_service.h"
#import "components/enterprise/browser/reporting/chrome_profile_request_generator.h"
#import "components/enterprise/browser/reporting/common_pref_names.h"
#import "components/enterprise/browser/reporting/report_scheduler.h"
#import "components/enterprise/browser/reporting/reporting_delegate_factory.h"
#import "components/enterprise/browser/reporting/saas_usage/saas_usage_reporting_delegate_factory.h"
#import "components/policy/core/common/cloud/cloud_policy_client.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/policy/model/reporting/features.h"
#import "ios/chrome/browser/policy/model/reporting/reporting_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

namespace enterprise_reporting {

CloudProfileReportingServiceIOS::CloudProfileReportingServiceIOS(
    enterprise::ProfileIdService* profile_id_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    std::string_view profile_name,
    std::unique_ptr<ReportingDelegateFactory> reporting_delegate_factory,
    device_signals::SignalsAggregator* signals_aggregator,
    std::unique_ptr<SaasUsageReportingDelegateFactory>
        saas_usage_reporting_delegate_factory,
    PrefService* pref_service)
    : profile_id_service_(profile_id_service),
      signals_aggregator_(signals_aggregator),
      pref_service_(pref_service),
      url_loader_factory_(std::move(url_loader_factory)),
      profile_name_(profile_name),
      reporting_delegate_factory_(std::move(reporting_delegate_factory)),
      saas_usage_reporting_delegate_factory_(
          std::move(saas_usage_reporting_delegate_factory)) {
  Init();
}

CloudProfileReportingServiceIOS::~CloudProfileReportingServiceIOS() = default;

void CloudProfileReportingServiceIOS::Shutdown() {
  pref_change_registrar_.Reset();

  ResetReportScheduler();
  ResetSaasUsageReportScheduler();

  // Drop every reference to objects owned by the profile or by other
  // KeyedServices: none of them may be used past this point, and some of them
  // will be destroyed before this object is.
  reporting_delegate_factory_.reset();
  saas_usage_reporting_delegate_factory_.reset();
  url_loader_factory_.reset();
  profile_id_service_ = nullptr;
  signals_aggregator_ = nullptr;
  pref_service_ = nullptr;
}

void CloudProfileReportingServiceIOS::Init() {
  if (!base::FeatureList::IsEnabled(kCloudProfileReporting) || !pref_service_) {
    return;
  }

  pref_change_registrar_.Init(pref_service_);
  auto report_scheduler_callback = base::BindRepeating(
      &CloudProfileReportingServiceIOS::OnReportSchedulerPrefsChanged,
      base::Unretained(this));
  pref_change_registrar_.Add(kCloudProfileReportingEnabled,
                             report_scheduler_callback);
  pref_change_registrar_.Add(kUserSecuritySignalsReporting,
                             report_scheduler_callback);

  if (saas_usage_reporting_delegate_factory_) {
    pref_change_registrar_.Add(
        kSaasUsageDomainUrlsForProfile,
        base::BindRepeating(
            &CloudProfileReportingServiceIOS::OnSaasUsageReportingPrefChanged,
            base::Unretained(this)));
  }

  // Defer startup scheduler creation to `BEST_EFFORT` so initial profile
  // report uploads do not contend with critical startup policy fetches.
  if (IsReportSchedulerNeeded()) {
    ScheduleCreateReportScheduler(
        web::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT}));
  }
  if (IsSaasUsageReportSchedulerNeeded()) {
    ScheduleCreateSaasUsageReportScheduler(
        web::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT}));
  }
}

bool CloudProfileReportingServiceIOS::IsReportSchedulerNeeded() const {
  return pref_service_ &&
         (pref_service_->GetBoolean(kCloudProfileReportingEnabled) ||
          pref_service_->GetBoolean(kUserSecuritySignalsReporting));
}

bool CloudProfileReportingServiceIOS::IsSaasUsageReportSchedulerNeeded() const {
  return pref_service_ && saas_usage_reporting_delegate_factory_ &&
         !pref_service_->GetList(kSaasUsageDomainUrlsForProfile).empty();
}

void CloudProfileReportingServiceIOS::OnReportSchedulerPrefsChanged() {
  if (!IsReportSchedulerNeeded()) {
    ResetReportScheduler();
    return;
  }
  if (!report_scheduler_) {
    // Post to the current sequence rather than constructing `ReportScheduler`
    // synchronously inside `PrefNotifierImpl::FireObservers()`:
    // `ReportScheduler` and `UserSecuritySignalsService` register observers for
    // the same reporting prefs during construction, which would otherwise
    // receive a duplicate notification in the same `FireObservers()` pass.
    ScheduleCreateReportScheduler(
        base::SequencedTaskRunner::GetCurrentDefault());
  }
}

void CloudProfileReportingServiceIOS::OnSaasUsageReportingPrefChanged() {
  if (!IsSaasUsageReportSchedulerNeeded()) {
    ResetSaasUsageReportScheduler();
    return;
  }
  if (!saas_usage_report_scheduler_) {
    ScheduleCreateSaasUsageReportScheduler(
        base::SequencedTaskRunner::GetCurrentDefault());
  }
}

void CloudProfileReportingServiceIOS::ScheduleCreateReportScheduler(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  if (create_report_scheduler_weak_factory_.HasWeakPtrs()) {
    return;
  }
  task_runner->PostTask(
      FROM_HERE,
      base::BindOnce(&CloudProfileReportingServiceIOS::CreateReportScheduler,
                     create_report_scheduler_weak_factory_.GetWeakPtr()));
}

void CloudProfileReportingServiceIOS::ScheduleCreateSaasUsageReportScheduler(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  if (create_saas_scheduler_weak_factory_.HasWeakPtrs()) {
    return;
  }
  task_runner->PostTask(
      FROM_HERE,
      base::BindOnce(
          &CloudProfileReportingServiceIOS::CreateSaasUsageReportScheduler,
          create_saas_scheduler_weak_factory_.GetWeakPtr()));
}

void CloudProfileReportingServiceIOS::CreateReportScheduler() {
  CHECK(IsReportSchedulerNeeded());
  CHECK(!report_scheduler_);
  CHECK(!cloud_policy_client_);

  std::string profile_id = "";
  if (profile_id_service_) {
    profile_id = profile_id_service_->GetProfileId().value_or("");
  }
  cloud_policy_client_ = std::make_unique<policy::CloudPolicyClient>(
      profile_id,
      GetApplicationContext()
          ->GetBrowserPolicyConnector()
          ->device_management_service(),
      url_loader_factory_, policy::CloudPolicyClient::DeviceDMTokenCallback());

  CHECK(reporting_delegate_factory_);
  ReportScheduler::CreateParams params;
  params.client = cloud_policy_client_.get();
  params.delegate = reporting_delegate_factory_->GetReportSchedulerDelegate();

  // Only start scheduling reports if kPoliciesEverFetchedWithProfileId is
  // true or when it flips to true.
  params.require_policy_fetch_with_profile_id = true;
  params.profile_request_generator =
      std::make_unique<ChromeProfileRequestGenerator>(
          base::FilePath(SanitizeProfilePath(profile_name_)),
          reporting_delegate_factory_.get(), signals_aggregator_);
  report_scheduler_ = std::make_unique<ReportScheduler>(std::move(params));
}

void CloudProfileReportingServiceIOS::CreateSaasUsageReportScheduler() {
  CHECK(IsSaasUsageReportSchedulerNeeded());
  CHECK(!saas_usage_report_scheduler_);

  saas_usage_report_scheduler_ = SaasUsageReportScheduler::Create(
      "profile", saas_usage_reporting_delegate_factory_.get());
}

void CloudProfileReportingServiceIOS::ResetReportScheduler() {
  // Cancel any pending creation task so it cannot recreate the scheduler after
  // reporting is disabled or during shutdown.
  create_report_scheduler_weak_factory_.InvalidateWeakPtrs();
  // Destroy `report_scheduler_` before `cloud_policy_client_` because
  // `ReportScheduler` holds a raw pointer to `cloud_policy_client_`.
  report_scheduler_.reset();
  cloud_policy_client_.reset();
}

void CloudProfileReportingServiceIOS::ResetSaasUsageReportScheduler() {
  create_saas_scheduler_weak_factory_.InvalidateWeakPtrs();
  saas_usage_report_scheduler_.reset();
}

}  // namespace enterprise_reporting
