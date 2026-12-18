// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/reporting/cloud_profile_reporting_service_ios.h"

#import <initializer_list>
#import <memory>
#import <string>
#import <utility>

#import "base/files/file_path.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/task/single_thread_task_runner.h"
#import "base/task/task_traits.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/enterprise/browser/reporting/common_pref_names.h"
#import "components/enterprise/browser/reporting/report_scheduler.h"
#import "components/enterprise/browser/reporting/saas_usage/saas_usage_report_scheduler.h"
#import "components/enterprise/browser/reporting/saas_usage/saas_usage_reporting_delegate_factory.h"
#import "components/policy/core/common/cloud/cloud_external_data_manager.h"
#import "components/policy/core/common/cloud/cloud_policy_client.h"
#import "components/policy/core/common/cloud/cloud_policy_constants.h"
#import "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#import "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#import "components/policy/proto/device_management_backend.pb.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/policy/model/reporting/features.h"
#import "ios/chrome/browser/policy/model/reporting/reporting_delegate_factory_ios.h"
#import "ios/chrome/browser/policy/model/reporting/saas_usage/saas_usage_reporting_delegate_factory_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "services/network/test/test_network_connection_tracker.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace enterprise_reporting {

namespace {

constexpr char kDMToken1[] = "dm_token_1";
constexpr char kClientId1[] = "client_id_1";
constexpr char kDMToken2[] = "dm_token_2";
constexpr char kClientId2[] = "client_id_2";
constexpr char kSaasDomain1[] = "https://example.com";
constexpr char kSaasDomain2[] = "https://another.example.com";

class CountingReportingDelegateFactory : public ReportingDelegateFactoryIOS {
 public:
  using ReportingDelegateFactoryIOS::GetReportSchedulerDelegate;

  CountingReportingDelegateFactory(ProfileIOS* profile, int* call_count)
      : ReportingDelegateFactoryIOS(profile), call_count_(call_count) {}
  ~CountingReportingDelegateFactory() override = default;

  // ReportingDelegateFactory:
  std::unique_ptr<ReportScheduler::Delegate> GetReportSchedulerDelegate()
      const override {
    ++(*call_count_);
    return ReportingDelegateFactoryIOS::GetReportSchedulerDelegate();
  }

 private:
  raw_ptr<int> call_count_;
};

class CountingSaasUsageReportingDelegateFactory
    : public SaasUsageReportingDelegateFactory {
 public:
  CountingSaasUsageReportingDelegateFactory(ProfileIOS* profile,
                                            int* call_count)
      : inner_(SaasUsageReportingDelegateFactoryIOS::CreateForProfile(profile)),
        call_count_(call_count) {}
  ~CountingSaasUsageReportingDelegateFactory() override = default;

  // SaasUsageReportingDelegateFactory:
  PrefService* GetPrefService() const override {
    return inner_->GetPrefService();
  }

  std::unique_ptr<SaasUsageReportFactory::Delegate>
  GetSaasUsageReportFactoryDelegate() const override {
    ++(*call_count_);
    return inner_->GetSaasUsageReportFactoryDelegate();
  }

  std::unique_ptr<SaasUsageReportUploader> GetSaasUsageReportUploader()
      const override {
    return inner_->GetSaasUsageReportUploader();
  }

  std::unique_ptr<SaasUsageReportScheduler::Delegate>
  GetSaasUsageReportSchedulerDelegate() const override {
    return inner_->GetSaasUsageReportSchedulerDelegate();
  }

 private:
  std::unique_ptr<SaasUsageReportingDelegateFactoryIOS> inner_;
  raw_ptr<int> call_count_;
};

}  // namespace

class CloudProfileReportingServiceIOSTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    auto store = std::make_unique<policy::MockUserCloudPolicyStore>(
        policy::dm_protocol::GetChromeUserPolicyType());
    store_ = store.get();

    auto user_cloud_policy_manager =
        std::make_unique<policy::UserCloudPolicyManager>(
            std::move(store), /*extension_install_store=*/nullptr,
            base::FilePath(),
            /*cloud_external_data_manager=*/nullptr,
            base::SingleThreadTaskRunner::GetCurrentDefault(),
            network::TestNetworkConnectionTracker::CreateGetter());

    TestProfileIOS::Builder builder;
    builder.SetUserCloudPolicyManager(std::move(user_cloud_policy_manager));
    profile_ = std::move(builder).Build();

    // Prevent immediate report triggers when UI tasks are flushed.
    profile_->GetPrefs()->SetTime(kLastUploadTimestamp, base::Time::Now());
    profile_->GetPrefs()->SetTime(kSaasUsageReportLastTriggerTime,
                                  base::Time::Now());
  }

  void TearDown() override {
    if (service_) {
      service_->Shutdown();
      service_.reset();
    }
    PlatformTest::TearDown();
  }

  // Creates the service under test the same way
  // `CloudProfileReportingServiceFactoryIOS::BuildServiceInstanceFor()` does.
  void CreateService(PrefService* pref_service) {
    service_ = std::make_unique<CloudProfileReportingServiceIOS>(
        /*profile_id_service=*/nullptr, profile_->GetSharedURLLoaderFactory(),
        profile_->GetProfileName(),
        std::make_unique<CountingReportingDelegateFactory>(
            profile_.get(), &create_delegate_call_count_),
        /*signals_aggregator=*/nullptr,
        std::make_unique<CountingSaasUsageReportingDelegateFactory>(
            profile_.get(), &create_saas_scheduler_call_count_),
        pref_service);
  }

  void CreateService() { CreateService(profile_->GetPrefs()); }

  // Flushes both default-priority and `BEST_EFFORT` UI tasks.
  void FlushUITasks() {
    base::RunLoop run_loop;
    web::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
        ->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Puts a policy carrying a DM token and a client id into the store, as if
  // the profile had been enrolled.
  void SetEnrolledPolicyData(const std::string& dm_token = kDMToken1,
                             const std::string& client_id = kClientId1) {
    auto policy_data = std::make_unique<enterprise_management::PolicyData>();
    policy_data->set_request_token(dm_token);
    policy_data->set_device_id(client_id);
    store_->set_policy_data_for_testing(std::move(policy_data));
  }

  void SetSaasUsageDomainUrls(std::initializer_list<const char*> domains) {
    base::ListValue list;
    for (const char* domain : domains) {
      list.Append(domain);
    }
    profile_->GetPrefs()->SetList(kSaasUsageDomainUrlsForProfile,
                                  std::move(list));
  }

  int create_delegate_call_count_ = 0;
  int create_saas_scheduler_call_count_ = 0;
  base::test::ScopedFeatureList scoped_feature_list_{kCloudProfileReporting};
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  // Owned by the `UserCloudPolicyManager`, itself owned by `profile_`.
  raw_ptr<policy::MockUserCloudPolicyStore> store_ = nullptr;
  // Declared last so that it is destroyed before `profile_` and `store_`.
  std::unique_ptr<CloudProfileReportingServiceIOS> service_;
};

// When no profile reporting prefs are enabled, neither scheduler is created.
TEST_F(CloudProfileReportingServiceIOSTest,
       NoSchedulersCreatedWhenReportingPrefsDisabled) {
  CreateService();
  FlushUITasks();

  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);
  EXPECT_EQ(create_delegate_call_count_, 0);
  EXPECT_EQ(create_saas_scheduler_call_count_, 0);
}

// When `kCloudProfileReportingEnabled` is already enabled at startup,
// `ReportScheduler` creation is deferred to `BEST_EFFORT` and does not create
// `SaasUsageReportScheduler`.
TEST_F(CloudProfileReportingServiceIOSTest,
       ReportSchedulerCreatedAtStartupWhenCloudProfileReportingEnabled) {
  SetEnrolledPolicyData(kDMToken1, kClientId1);
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  profile_->GetPrefs()->SetBoolean(kPoliciesEverFetchedWithProfileId, true);

  CreateService();
  EXPECT_EQ(service_->report_scheduler(), nullptr);

  FlushUITasks();
  ASSERT_NE(service_->report_scheduler(), nullptr);
  ASSERT_NE(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_TRUE(service_->report_scheduler()->IsNextReportScheduledForTesting());
  EXPECT_TRUE(service_->cloud_policy_client_for_testing()->is_registered());
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->dm_token(), kDMToken1);
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->client_id(),
            kClientId1);
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);
  EXPECT_EQ(create_delegate_call_count_, 1);
}

// When `kUserSecuritySignalsReporting` is already enabled at startup,
// `ReportScheduler` creation is deferred to `BEST_EFFORT`.
TEST_F(CloudProfileReportingServiceIOSTest,
       ReportSchedulerCreatedAtStartupWhenUserSecuritySignalsEnabled) {
  profile_->GetPrefs()->SetBoolean(kUserSecuritySignalsReporting, true);

  CreateService();
  EXPECT_EQ(service_->report_scheduler(), nullptr);

  FlushUITasks();
  EXPECT_NE(service_->report_scheduler(), nullptr);
  EXPECT_NE(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);
  EXPECT_EQ(create_delegate_call_count_, 1);
}

// Disabling reporting before the startup `BEST_EFFORT` task runs must cancel
// `ReportScheduler` creation.
TEST_F(CloudProfileReportingServiceIOSTest,
       StartupCreateTaskCancelledWhenPrefDisabledBeforeBestEffortRuns) {
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);

  CreateService();
  EXPECT_EQ(service_->report_scheduler(), nullptr);

  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, false);
  FlushUITasks();

  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(create_delegate_call_count_, 0);
}

// Enabling both status and signals reporting prefs at runtime coalesces into a
// single `ReportScheduler` creation and registers `CloudPolicyClient`.
TEST_F(CloudProfileReportingServiceIOSTest,
       ReportSchedulerCreatedOnRuntimePrefChangeAndCoalesced) {
  CreateService();
  FlushUITasks();
  EXPECT_EQ(service_->report_scheduler(), nullptr);

  SetEnrolledPolicyData(kDMToken1, kClientId1);
  profile_->GetPrefs()->SetBoolean(kPoliciesEverFetchedWithProfileId, true);
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  profile_->GetPrefs()->SetBoolean(kUserSecuritySignalsReporting, true);

  FlushUITasks();
  ASSERT_NE(service_->report_scheduler(), nullptr);
  ASSERT_NE(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(create_delegate_call_count_, 1);
  EXPECT_TRUE(service_->report_scheduler()->IsNextReportScheduledForTesting());
  EXPECT_TRUE(service_->cloud_policy_client_for_testing()->is_registered());
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->dm_token(), kDMToken1);
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->client_id(),
            kClientId1);
}

// `ReportScheduler` and `CloudPolicyClient` remain intact as long as at least
// one reporting pref stays enabled, and are synchronously torn down once both
// are disabled.
TEST_F(CloudProfileReportingServiceIOSTest,
       ReportSchedulerKeptWhileAnyReportingPrefRemainsEnabled) {
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  profile_->GetPrefs()->SetBoolean(kUserSecuritySignalsReporting, true);
  CreateService();
  FlushUITasks();

  ReportScheduler* initial_scheduler = service_->report_scheduler();
  policy::CloudPolicyClient* initial_client =
      service_->cloud_policy_client_for_testing();
  ASSERT_NE(initial_scheduler, nullptr);
  ASSERT_NE(initial_client, nullptr);
  EXPECT_EQ(create_delegate_call_count_, 1);

  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, false);
  FlushUITasks();
  EXPECT_EQ(service_->report_scheduler(), initial_scheduler);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), initial_client);
  EXPECT_EQ(create_delegate_call_count_, 1);

  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  profile_->GetPrefs()->SetBoolean(kUserSecuritySignalsReporting, false);
  FlushUITasks();
  EXPECT_EQ(service_->report_scheduler(), initial_scheduler);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), initial_client);
  EXPECT_EQ(create_delegate_call_count_, 1);

  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, false);
  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);
}

// Clearing reporting prefs (e.g. on sign-out) tears down `CloudPolicyClient` so
// a subsequent enablement under a new user creates a fresh client registered
// with the new DMToken and ClientId.
TEST_F(CloudProfileReportingServiceIOSTest,
       DisablingReportingAndReenablingResetsDMToken) {
  profile_->GetPrefs()->SetBoolean(kPoliciesEverFetchedWithProfileId, true);
  CreateService();

  // User 1 signs in and receives reporting policy.
  SetEnrolledPolicyData(kDMToken1, kClientId1);
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  FlushUITasks();
  ASSERT_NE(service_->report_scheduler(), nullptr);
  ASSERT_NE(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_TRUE(service_->cloud_policy_client_for_testing()->is_registered());
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->dm_token(), kDMToken1);
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->client_id(),
            kClientId1);

  // User 1 signs out, clearing policy data and flipping reporting prefs off.
  store_->set_policy_data_for_testing(nullptr);
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, false);
  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);

  // User 2 signs in and receives reporting policy with a new DMToken/ClientId.
  SetEnrolledPolicyData(kDMToken2, kClientId2);
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  FlushUITasks();
  ASSERT_NE(service_->report_scheduler(), nullptr);
  ASSERT_NE(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(create_delegate_call_count_, 2);
  EXPECT_TRUE(service_->cloud_policy_client_for_testing()->is_registered());
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->dm_token(), kDMToken2);
  EXPECT_EQ(service_->cloud_policy_client_for_testing()->client_id(),
            kClientId2);
}

// `SaasUsageReportScheduler` is driven independently by
// `kSaasUsageDomainUrlsForProfile`, without creating `ReportScheduler`.
TEST_F(CloudProfileReportingServiceIOSTest,
       SaasUsageReportSchedulerLifecycleDrivenIndependentlyByPref) {
  SetSaasUsageDomainUrls({kSaasDomain1});
  CreateService();
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);

  FlushUITasks();
  SaasUsageReportScheduler* initial_scheduler =
      service_->saas_usage_report_scheduler();
  ASSERT_NE(initial_scheduler, nullptr);
  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(create_saas_scheduler_call_count_, 1);

  // Updating to another non-empty domain list keeps the existing scheduler.
  SetSaasUsageDomainUrls({kSaasDomain1, kSaasDomain2});
  FlushUITasks();
  EXPECT_EQ(service_->saas_usage_report_scheduler(), initial_scheduler);
  EXPECT_EQ(create_saas_scheduler_call_count_, 1);

  // Clearing the domain list synchronously tears down the scheduler.
  SetSaasUsageDomainUrls({});
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);

  // Setting a non-empty domain list again creates a new scheduler.
  SetSaasUsageDomainUrls({kSaasDomain2});
  FlushUITasks();
  EXPECT_NE(service_->saas_usage_report_scheduler(), nullptr);
  EXPECT_EQ(create_saas_scheduler_call_count_, 2);
}

// Clearing `kSaasUsageDomainUrlsForProfile` before the startup `BEST_EFFORT`
// task runs cancels `SaasUsageReportScheduler` creation.
TEST_F(CloudProfileReportingServiceIOSTest,
       SaasUsageStartupCreateTaskCancelledWhenPrefClearedBeforeBestEffortRuns) {
  SetSaasUsageDomainUrls({kSaasDomain1});
  CreateService();
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);

  SetSaasUsageDomainUrls({});
  FlushUITasks();
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);
  EXPECT_EQ(create_saas_scheduler_call_count_, 0);
}

// Without a `PrefService`, no schedulers are created.
TEST_F(CloudProfileReportingServiceIOSTest,
       NoSchedulersCreatedWithoutPrefService) {
  CreateService(/*pref_service=*/nullptr);
  FlushUITasks();
  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);
}

// After `Shutdown()`, the service tears down active schedulers and stops
// reacting to pref changes.
TEST_F(CloudProfileReportingServiceIOSTest,
       ShutdownStopsObservingPrefsAndResetsSchedulers) {
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  SetSaasUsageDomainUrls({kSaasDomain1});
  CreateService();
  FlushUITasks();
  ASSERT_NE(service_->report_scheduler(), nullptr);
  ASSERT_NE(service_->saas_usage_report_scheduler(), nullptr);

  service_->Shutdown();
  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);

  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, false);
  profile_->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  SetSaasUsageDomainUrls({});
  SetSaasUsageDomainUrls({kSaasDomain2});
  FlushUITasks();
  EXPECT_EQ(service_->report_scheduler(), nullptr);
  EXPECT_EQ(service_->cloud_policy_client_for_testing(), nullptr);
  EXPECT_EQ(service_->saas_usage_report_scheduler(), nullptr);
}

}  // namespace enterprise_reporting
