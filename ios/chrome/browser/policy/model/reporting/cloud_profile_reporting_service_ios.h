// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_POLICY_MODEL_REPORTING_CLOUD_PROFILE_REPORTING_SERVICE_IOS_H_
#define IOS_CHROME_BROWSER_POLICY_MODEL_REPORTING_CLOUD_PROFILE_REPORTING_SERVICE_IOS_H_

#include <memory>
#include <string>
#include <string_view>

#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/memory/weak_ptr.h"
#import "components/enterprise/browser/reporting/report_scheduler.h"
#import "components/enterprise/browser/reporting/saas_usage/saas_usage_report_scheduler.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/policy/core/common/cloud/cloud_policy_client.h"
#import "components/prefs/pref_change_registrar.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

class PrefService;

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace device_signals {
class SignalsAggregator;
}  // namespace device_signals

namespace enterprise {
class ProfileIdService;
}  // namespace enterprise

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace enterprise_reporting {

class ReportingDelegateFactory;
class SaasUsageReportingDelegateFactory;

class CloudProfileReportingServiceIOS : public KeyedService {
 public:
  CloudProfileReportingServiceIOS(
      enterprise::ProfileIdService* profile_id_service,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::string_view profile_name,
      std::unique_ptr<ReportingDelegateFactory> reporting_delegate_factory,
      device_signals::SignalsAggregator* signals_aggregator,
      std::unique_ptr<SaasUsageReportingDelegateFactory>
          saas_usage_reporting_delegate_factory,
      PrefService* pref_service);
  CloudProfileReportingServiceIOS(const CloudProfileReportingServiceIOS&) =
      delete;
  CloudProfileReportingServiceIOS& operator=(
      const CloudProfileReportingServiceIOS&) = delete;
  ~CloudProfileReportingServiceIOS() override;

  ReportScheduler* report_scheduler() { return report_scheduler_.get(); }
  SaasUsageReportScheduler* saas_usage_report_scheduler() {
    return saas_usage_report_scheduler_.get();
  }
  policy::CloudPolicyClient* cloud_policy_client_for_testing() {
    return cloud_policy_client_.get();
  }

  // KeyedService:
  void Shutdown() override;

 private:
  // Registers pref observers for profile reporting policies and schedules
  // initial scheduler creation on `BEST_EFFORT` if any reporting policy is
  // already enabled.
  void Init();

  // Returns true if either status or security signals profile reporting is
  // enabled by policy pref.
  bool IsReportSchedulerNeeded() const;

  // Returns true if SaaS usage profile reporting is configured and a delegate
  // factory was provided.
  bool IsSaasUsageReportSchedulerNeeded() const;

  // Handles changes to `kCloudProfileReportingEnabled` and
  // `kUserSecuritySignalsReporting`.
  void OnReportSchedulerPrefsChanged();

  // Handles changes to `kSaasUsageDomainUrlsForProfile`.
  void OnSaasUsageReportingPrefChanged();

  // Schedules `CreateReportScheduler()` on `task_runner`, coalescing into any
  // already-pending creation task.
  void ScheduleCreateReportScheduler(
      scoped_refptr<base::SequencedTaskRunner> task_runner);

  // Schedules `CreateSaasUsageReportScheduler()` on `task_runner`, coalescing
  // into any already-pending creation task.
  void ScheduleCreateSaasUsageReportScheduler(
      scoped_refptr<base::SequencedTaskRunner> task_runner);

  // Creates `cloud_policy_client_` and `report_scheduler_`. Must only be called
  // while `report_scheduler_` is null and `IsReportSchedulerNeeded()` is true.
  void CreateReportScheduler();

  // Creates `saas_usage_report_scheduler_`. Must only be called while
  // `saas_usage_report_scheduler_` is null and
  // `IsSaasUsageReportSchedulerNeeded()` is true.
  void CreateSaasUsageReportScheduler();

  // Cancels any pending `ReportScheduler` creation task and destroys
  // `report_scheduler_` and `cloud_policy_client_`.
  void ResetReportScheduler();

  // Cancels any pending `SaasUsageReportScheduler` creation task and destroys
  // `saas_usage_report_scheduler_`.
  void ResetSaasUsageReportScheduler();

  std::unique_ptr<policy::CloudPolicyClient> cloud_policy_client_;
  std::unique_ptr<ReportScheduler> report_scheduler_;
  std::unique_ptr<SaasUsageReportScheduler> saas_usage_report_scheduler_;

  // `profile_id_service_` and `signals_aggregator_` are KeyedServices of the
  // same profile. CloudProfileReportingServiceFactoryIOS declares DependsOn()
  // for both of their factories, so they are guaranteed to be shut down and
  // destroyed after this service. `pref_service_` is owned by the profile, so
  // it outlives every `KeyedService`. Additionally, `Shutdown()` clears all
  // three pointers before any `KeyedService` of the profile is destroyed
  // (two-phase shutdown), so they never hold the address of a freed object.
  raw_ptr<enterprise::ProfileIdService> profile_id_service_;
  raw_ptr<device_signals::SignalsAggregator> signals_aggregator_;
  raw_ptr<PrefService> pref_service_;

  // Needed to create/recreate the schedulers across policy pref changes.
  // Released in `Shutdown()`.
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const std::string profile_name_;
  std::unique_ptr<ReportingDelegateFactory> reporting_delegate_factory_;
  std::unique_ptr<SaasUsageReportingDelegateFactory>
      saas_usage_reporting_delegate_factory_;

  PrefChangeRegistrar pref_change_registrar_;

  // Reserved solely for pending `ReportScheduler` creation tasks so
  // `HasWeakPtrs()` can coalesce duplicate requests and
  // `InvalidateWeakPtrs()` can cancel creation when reporting is disabled.
  base::WeakPtrFactory<CloudProfileReportingServiceIOS>
      create_report_scheduler_weak_factory_{this};

  // Reserved solely for pending `SaasUsageReportScheduler` creation tasks so
  // `HasWeakPtrs()` can coalesce duplicate requests and
  // `InvalidateWeakPtrs()` can cancel creation when SaaS reporting is disabled.
  base::WeakPtrFactory<CloudProfileReportingServiceIOS>
      create_saas_scheduler_weak_factory_{this};
};

}  // namespace enterprise_reporting

#endif  // IOS_CHROME_BROWSER_POLICY_MODEL_REPORTING_CLOUD_PROFILE_REPORTING_SERVICE_IOS_H_
